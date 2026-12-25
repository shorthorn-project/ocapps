#include "ocapps/core/icon_extract.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string_view>
#include <unordered_map>
#include <vector>

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.h>

#ifdef OCAPPS_ENABLE_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

#include "ocapps/core/image.hpp"
#include "ocapps/core/utils.hpp"

namespace ocapps::icon_extract {

    namespace {

        using image::RgbaImage;

        constexpr size_t kMaxEntryBytes = 96u * 1024u * 1024u;
        constexpr size_t kMaxImageBytes = 16u * 1024u * 1024u;
        constexpr uint32_t kEndOfChain = 0xFFFFFFFEu;
        constexpr uint32_t kFreeSect = 0xFFFFFFFFu;
        constexpr uint32_t kFatSect = 0xFFFFFFFDu;
        constexpr uint32_t kDifatSect = 0xFFFFFFFCu;

        uint16_t rd16(const uint8_t* p) {
            return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
        }

        uint32_t rd32(const uint8_t* p) {
            return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
        }

        bool is_pe_sig(const uint8_t* p, size_t n) {
            if (!p || n < 64 || p[0] != 'M' || p[1] != 'Z') return false;
            const uint32_t pe_off = rd32(p + 60);
            return pe_off <= n && 24u <= n - pe_off && std::memcmp(p + pe_off, "PE\0\0", 4) == 0;
        }

        bool is_cfbf_sig(const uint8_t* p, size_t n) {
            static constexpr uint8_t kMagic[8] = {0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};
            return p && n >= 512 && std::memcmp(p, kMagic, 8) == 0;
        }

        bool is_zip_sig(const uint8_t* p, size_t n) {
            return p && n >= 4 && p[0] == 'P' && p[1] == 'K' && p[2] == 3 && p[3] == 4;
        }

        struct PeSec {
            uint32_t vaddr = 0;
            uint32_t vsize = 0;
            uint32_t raw_ptr = 0;
            uint32_t raw_size = 0;
        };

        bool pe_rva_to_off(const std::vector<PeSec>& secs, uint32_t rva, uint64_t& off) {
            for (const auto& s : secs) {
                const uint32_t span = std::max(s.vsize, s.raw_size);
                if (rva >= s.vaddr && rva - s.vaddr < span) {
                    const uint32_t delta = rva - s.vaddr;
                    if (delta >= s.raw_size) return false;
                    off = static_cast<uint64_t>(s.raw_ptr) + delta;
                    return true;
                }
            }
            return false;
        }

        struct RsrcData {
            uint32_t rva = 0;
            uint32_t size = 0;
        };

        bool pe_first_leaf(const uint8_t* rsrc, size_t rsrc_sz, uint32_t dir_off, RsrcData& out) {
            if (dir_off > rsrc_sz || 16u > rsrc_sz - dir_off) return false;
            const uint32_t total = static_cast<uint32_t>(rd16(rsrc + dir_off + 12)) + rd16(rsrc + dir_off + 14);
            for (uint32_t i = 0; i < total; ++i) {
                const uint64_t e = static_cast<uint64_t>(dir_off) + 16ull + static_cast<uint64_t>(i) * 8ull;
                if (e > rsrc_sz || 8u > rsrc_sz - e) return false;
                const uint32_t sub = rd32(rsrc + e + 4);
                if ((sub & 0x80000000u) == 0 && sub <= rsrc_sz && 16u <= rsrc_sz - sub) {
                    out.rva = rd32(rsrc + sub);
                    out.size = rd32(rsrc + sub + 4);
                    if (out.size > 0) return true;
                }
            }
            return false;
        }

        struct PeReader {
            const uint8_t* mem = nullptr;
            size_t mem_sz = 0;
            std::ifstream* file = nullptr;
            uint64_t file_sz = 0;

            uint64_t size() const { return mem ? mem_sz : file_sz; }

            bool read_exact(uint64_t off, uint8_t* dst, size_t len) const {
                if (len == 0) return true;
                if (off > size() || len > size() - off) return false;
                if (mem) {
                    std::memcpy(dst, mem + off, len);
                    return true;
                }
                file->clear();
                file->seekg(static_cast<std::streamoff>(off), std::ios::beg);
                file->read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(len));
                return static_cast<size_t>(file->gcount()) == len;
            }
        };

        bool decode_pe_icon_reader(const PeReader& rd, int target_size, RgbaImage& out) {
            std::array<uint8_t, 64> dos{};
            if (!rd.read_exact(0, dos.data(), dos.size()) || dos[0] != 'M' || dos[1] != 'Z') return false;
            const uint32_t pe_off = rd32(dos.data() + 60);
            std::array<uint8_t, 24> coff{};
            if (!rd.read_exact(pe_off, coff.data(), coff.size()) || std::memcmp(coff.data(), "PE\0\0", 4) != 0) {
                return false;
            }

            const uint16_t num_secs = rd16(coff.data() + 6);
            const uint16_t opt_sz = rd16(coff.data() + 20);
            if (opt_sz < 120 || num_secs == 0 || num_secs > 128) return false;

            const uint64_t opt_off = static_cast<uint64_t>(pe_off) + 24ull;
            std::vector<uint8_t> opt(opt_sz);
            if (!rd.read_exact(opt_off, opt.data(), opt_sz)) return false;

            const uint16_t magic = rd16(opt.data());
            const size_t dd_off = (magic == 0x20bu) ? 112u : (magic == 0x10bu ? 96u : 0u);
            if (dd_off == 0u || dd_off + 24u > opt_sz) return false;

            const uint32_t rsrc_rva = rd32(opt.data() + dd_off + 16u);
            const uint32_t rsrc_va_sz = rd32(opt.data() + dd_off + 20u);
            if (rsrc_rva == 0 || rsrc_va_sz < 16) return false;

            const uint64_t sec_off = opt_off + opt_sz;
            std::vector<uint8_t> sec_raw(static_cast<size_t>(num_secs) * 40u);
            if (!rd.read_exact(sec_off, sec_raw.data(), sec_raw.size())) return false;
            std::vector<PeSec> secs;
            secs.reserve(num_secs);
            for (uint16_t i = 0; i < num_secs; ++i) {
                const uint8_t* sp = sec_raw.data() + static_cast<size_t>(i) * 40u;
                secs.push_back(PeSec{rd32(sp + 12), rd32(sp + 8), rd32(sp + 20), rd32(sp + 16)});
            }

            uint64_t rsrc_file_off = 0;
            if (!pe_rva_to_off(secs, rsrc_rva, rsrc_file_off) || rsrc_file_off >= rd.size()) return false;
            const size_t rsrc_sz =
                static_cast<size_t>(std::min<uint64_t>({rsrc_va_sz, rd.size() - rsrc_file_off, kMaxImageBytes}));
            if (rsrc_sz < 16) return false;
            std::vector<uint8_t> rsrc_buf(rsrc_sz);
            if (!rd.read_exact(rsrc_file_off, rsrc_buf.data(), rsrc_sz)) return false;
            const uint8_t* rsrc = rsrc_buf.data();

            uint32_t grp_dir = 0;
            uint32_t ico_dir = 0;
            const uint32_t root_total = static_cast<uint32_t>(rd16(rsrc + 12)) + rd16(rsrc + 14);
            for (uint32_t i = 0; i < root_total; ++i) {
                const uint64_t e = 16ull + static_cast<uint64_t>(i) * 8ull;
                if (e > rsrc_sz || 8u > rsrc_sz - e) break;
                const uint32_t id = rd32(rsrc + e);
                const uint32_t sub = rd32(rsrc + e + 4);
                if ((id & 0x80000000u) == 0 && (sub & 0x80000000u) != 0) {
                    if (id == 14u) grp_dir = sub & 0x7FFFFFFFu;
                    else if (id == 3u) ico_dir = sub & 0x7FFFFFFFu;
                }
            }
            if (grp_dir == 0 || ico_dir == 0 || grp_dir > rsrc_sz || 16u > rsrc_sz - grp_dir || ico_dir > rsrc_sz ||
                16u > rsrc_sz - ico_dir) {
                return false;
            }

            std::unordered_map<uint16_t, RsrcData> icon_map;
            const uint32_t ico_total = static_cast<uint32_t>(rd16(rsrc + ico_dir + 12)) + rd16(rsrc + ico_dir + 14);
            for (uint32_t i = 0; i < ico_total; ++i) {
                const uint64_t e = static_cast<uint64_t>(ico_dir) + 16ull + static_cast<uint64_t>(i) * 8ull;
                if (e > rsrc_sz || 8u > rsrc_sz - e) break;
                const uint32_t id = rd32(rsrc + e);
                const uint32_t sub = rd32(rsrc + e + 4);
                if ((id & 0x80000000u) == 0 && (sub & 0x80000000u) != 0) {
                    RsrcData rdata{};
                    if (pe_first_leaf(rsrc, rsrc_sz, sub & 0x7FFFFFFFu, rdata)) {
                        icon_map[static_cast<uint16_t>(id & 0xFFFFu)] = rdata;
                    }
                }
            }

            const uint32_t grp_total = static_cast<uint32_t>(rd16(rsrc + grp_dir + 12)) + rd16(rsrc + grp_dir + 14);
            bool found_any = false;
            int best_group_score = -1000000;
            RgbaImage best_img;

            for (uint32_t gi = 0; gi < grp_total; ++gi) {
                const uint64_t e = static_cast<uint64_t>(grp_dir) + 16ull + static_cast<uint64_t>(gi) * 8ull;
                if (e > rsrc_sz || 8u > rsrc_sz - e) break;
                const uint32_t sub = rd32(rsrc + e + 4);
                if ((sub & 0x80000000u) == 0) continue;

                RsrcData grp_data{};
                if (!pe_first_leaf(rsrc, rsrc_sz, sub & 0x7FFFFFFFu, grp_data) || grp_data.size < 6 ||
                    grp_data.size > 65536u) {
                    continue;
                }
                uint64_t grp_off = 0;
                if (!pe_rva_to_off(secs, grp_data.rva, grp_off)) continue;
                std::vector<uint8_t> grp_buf(grp_data.size);
                if (!rd.read_exact(grp_off, grp_buf.data(), grp_data.size)) continue;

                const uint8_t* gp = grp_buf.data();
                if (rd16(gp) != 0 || rd16(gp + 2) != 1) continue;
                const uint16_t icon_count = rd16(gp + 4);
                if (icon_count == 0 || static_cast<size_t>(icon_count) * 14u > grp_data.size - 6u) continue;

                struct FrameRef {
                    uint8_t hdr[8];
                    uint64_t foff;
                    uint32_t sz;
                };
                std::vector<FrameRef> frames;
                frames.reserve(icon_count);
                uint64_t total_sz = 6ull;
                for (uint16_t k = 0; k < icon_count; ++k) {
                    const uint8_t* ge = gp + 6u + static_cast<size_t>(k) * 14u;
                    const auto it = icon_map.find(rd16(ge + 12));
                    if (it == icon_map.end() || it->second.size == 0 || it->second.size > kMaxImageBytes) continue;
                    uint64_t foff = 0;
                    if (!pe_rva_to_off(secs, it->second.rva, foff) || foff > rd.size() ||
                        it->second.size > rd.size() - foff) {
                        continue;
                    }
                    if (total_sz + 16ull + it->second.size > kMaxImageBytes) continue;
                    FrameRef fr{};
                    std::memcpy(fr.hdr, ge, 8);
                    fr.foff = foff;
                    fr.sz = it->second.size;
                    total_sz += 16ull + fr.sz;
                    frames.push_back(fr);
                }
                if (frames.empty()) continue;

                std::vector<uint8_t> ico_buf(static_cast<size_t>(total_sz));
                const uint16_t n = static_cast<uint16_t>(frames.size());
                ico_buf[0] = 0;
                ico_buf[1] = 0;
                ico_buf[2] = 1;
                ico_buf[3] = 0;
                ico_buf[4] = static_cast<uint8_t>(n & 0xFFu);
                ico_buf[5] = static_cast<uint8_t>(n >> 8);
                uint32_t off = 6u + static_cast<uint32_t>(n) * 16u;
                bool read_ok = true;
                for (size_t k = 0; k < frames.size(); ++k) {
                    uint8_t* ent = ico_buf.data() + 6u + k * 16u;
                    std::memcpy(ent, frames[k].hdr, 8);
                    std::memcpy(ent + 8, &frames[k].sz, 4);
                    std::memcpy(ent + 12, &off, 4);
                    if (!rd.read_exact(frames[k].foff, ico_buf.data() + off, frames[k].sz)) {
                        read_ok = false;
                        break;
                    }
                    off += frames[k].sz;
                }
                if (!read_ok) continue;

                RgbaImage cand_img;
                int fscore = 0;
                if (image::decode_ico_bytes(ico_buf.data(), ico_buf.size(), target_size, cand_img, &fscore)) {
                    const int gscore = fscore + (gi == 0 ? 500 : 0);
                    if (!found_any || gscore > best_group_score) {
                        found_any = true;
                        best_group_score = gscore;
                        best_img = std::move(cand_img);
                    }
                }
            }

            if (found_any) {
                out = std::move(best_img);
                return true;
            }
            return false;
        }

        bool decode_pe_icon(const uint8_t* data, size_t data_sz, int target_size, RgbaImage& out) {
            if (!is_pe_sig(data, data_sz)) return false;
            PeReader rd{};
            rd.mem = data;
            rd.mem_sz = data_sz;
            return decode_pe_icon_reader(rd, target_size, out);
        }

        bool decode_pe_icon_file(const std::filesystem::path& path, int target_size, RgbaImage& out) {
            std::error_code ec;
            const uint64_t fsz = std::filesystem::file_size(path, ec);
            if (ec || fsz < 64) return false;
            std::ifstream f(path, std::ios::binary);
            if (!f) return false;
            PeReader rd{};
            rd.file = &f;
            rd.file_sz = fsz;
            return decode_pe_icon_reader(rd, target_size, out);
        }

        std::string decode_msi_stream_name(const uint8_t* utf16_bytes, size_t byte_len) {
            static constexpr char kAlpha[65] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._";
            std::string out;
            const size_t chars = byte_len / 2u;
            for (size_t i = 0; i < chars; ++i) {
                const uint16_t c = rd16(utf16_bytes + i * 2u);
                if (c == 0) break;
                if (c >= 0x3800u && c < 0x4800u) {
                    const uint16_t v = static_cast<uint16_t>(c - 0x3800u);
                    out.push_back(kAlpha[v & 63u]);
                    out.push_back(kAlpha[(v >> 6) & 63u]);
                } else if (c >= 0x4800u && c < 0x4840u) {
                    out.push_back(kAlpha[c - 0x4800u]);
                } else if (c == 0x4840u) {
                    out.push_back('!');
                } else if (c < 128u) {
                    out.push_back(static_cast<char>(c));
                }
            }
            return out;
        }

#ifdef OCAPPS_ENABLE_LIBARCHIVE
        bool decode_libarchive_memory(const uint8_t* data, size_t size, const std::string& hint_name, int target_size,
                                      RgbaImage& out);
#endif

        bool decode_msi_icon(const uint8_t* data, size_t data_sz, const std::string& hint_name, int target_size,
                             RgbaImage& out) {
            if (!is_cfbf_sig(data, data_sz)) return false;

            const uint16_t major_ver = rd16(data + 26);
            const uint16_t sec_shift = rd16(data + 30);
            const uint16_t mini_shift = rd16(data + 32);
            if ((sec_shift != 9 && sec_shift != 12) || mini_shift < 3 || mini_shift > sec_shift) return false;

            const size_t sec_sz = size_t{1} << sec_shift;
            const size_t mini_sz = size_t{1} << mini_shift;
            const uint32_t first_dir = rd32(data + 48);
            const uint32_t mini_cutoff = rd32(data + 56);
            const uint32_t first_minifat = rd32(data + 60);
            const uint32_t num_minifat = rd32(data + 64);
            const uint32_t first_difat = rd32(data + 68);
            const uint32_t num_difat = rd32(data + 72);

            auto sector_ptr = [&](uint32_t sec) -> const uint8_t* {
                const uint64_t off = (static_cast<uint64_t>(sec) + 1ull) * sec_sz;
                if (off > data_sz || sec_sz > data_sz - off) return nullptr;
                return data + off;
            };

            std::vector<uint32_t> fat_secs;
            for (int i = 0; i < 109; ++i) {
                const uint32_t s = rd32(data + 76 + i * 4);
                if (s < kDifatSect) fat_secs.push_back(s);
            }
            uint32_t cur_difat = first_difat;
            for (uint32_t step = 0; step < num_difat && cur_difat < kDifatSect && step < 1024; ++step) {
                const uint8_t* dp = sector_ptr(cur_difat);
                if (!dp) break;
                const size_t entries = sec_sz / 4u - 1u;
                for (size_t i = 0; i < entries; ++i) {
                    const uint32_t s = rd32(dp + i * 4u);
                    if (s < kDifatSect) fat_secs.push_back(s);
                }
                cur_difat = rd32(dp + entries * 4u);
            }

            std::vector<uint32_t> fat;
            fat.reserve(fat_secs.size() * (sec_sz / 4u));
            for (uint32_t fs : fat_secs) {
                const uint8_t* fp = sector_ptr(fs);
                if (!fp) break;
                for (size_t i = 0; i < sec_sz / 4u; ++i) {
                    fat.push_back(rd32(fp + i * 4u));
                }
            }
            if (fat.empty()) return false;

            auto read_fat_chain = [&](uint32_t start, uint64_t max_bytes) -> std::vector<uint8_t> {
                std::vector<uint8_t> buf;
                if (start >= fat.size() || max_bytes == 0 || max_bytes > kMaxEntryBytes) return buf;
                buf.reserve(static_cast<size_t>(std::min<uint64_t>(max_bytes, 4u * 1024u * 1024u)));
                uint32_t cur = start;
                const size_t max_hops = std::min<size_t>(fat.size(), static_cast<size_t>(max_bytes / sec_sz) + 8u);
                for (size_t hop = 0; hop < max_hops && cur < fat.size(); ++hop) {
                    const uint8_t* sp = sector_ptr(cur);
                    if (!sp) break;
                    const size_t take = static_cast<size_t>(std::min<uint64_t>(sec_sz, max_bytes - buf.size()));
                    buf.insert(buf.end(), sp, sp + take);
                    if (buf.size() >= max_bytes) break;
                    const uint32_t nxt = fat[cur];
                    if (nxt >= kDifatSect || nxt == kEndOfChain || nxt == kFreeSect || nxt == kFatSect) break;
                    cur = nxt;
                }
                return buf;
            };

            std::vector<uint32_t> minifat;
            if (num_minifat > 0 && first_minifat < fat.size()) {
                const auto mf_raw = read_fat_chain(first_minifat, static_cast<uint64_t>(num_minifat) * sec_sz);
                minifat.reserve(mf_raw.size() / 4u);
                for (size_t i = 0; i + 4u <= mf_raw.size(); i += 4u) {
                    minifat.push_back(rd32(mf_raw.data() + i));
                }
            }

            const auto dir_raw = read_fat_chain(first_dir, 8u * 1024u * 1024u);
            if (dir_raw.size() < 128) return false;

            struct StreamEntry {
                std::string name;
                uint32_t start_sec = kEndOfChain;
                uint64_t size = 0;
                int score = 0;
            };

            uint32_t mini_root_sec = kEndOfChain;
            uint64_t mini_root_sz = 0;
            std::vector<StreamEntry> streams;
            std::vector<StreamEntry> cab_streams;
            const std::string hint_low = utils::lower_copy(hint_name);

            for (size_t off = 0; off + 128u <= dir_raw.size(); off += 128u) {
                const uint8_t* de = dir_raw.data() + off;
                const uint16_t name_bytes = std::min<uint16_t>(rd16(de + 64), 64u);
                const uint8_t obj_type = de[66];
                const uint32_t ssec = rd32(de + 116);
                uint64_t ssz = rd32(de + 120);
                if (major_ver >= 4) {
                    ssz |= static_cast<uint64_t>(rd32(de + 124)) << 32;
                }

                if (obj_type == 5) {
                    mini_root_sec = ssec;
                    mini_root_sz = ssz;
                } else if (obj_type == 2 && ssz >= 64 && ssz <= kMaxEntryBytes) {
                    const std::string decoded_name = decode_msi_stream_name(de, name_bytes);
                    const std::string low = utils::lower_copy(decoded_name);
                    if (ssz <= kMaxImageBytes) {
                        int sc = 0;
                        if (low.rfind("icon.", 0) == 0) sc += 300;
                        else if (low.find("icon") != std::string::npos) sc += 150;
                        else if (low.rfind("binary.", 0) == 0) sc -= 80;
                        if (!hint_low.empty() && low.find(hint_low) != std::string::npos) sc += 80;
                        if (low.find("unins") != std::string::npos || low.find("banner") != std::string::npos ||
                            low.find("dialog") != std::string::npos) {
                            sc -= 200;
                        }
                        streams.push_back(StreamEntry{decoded_name, ssec, ssz, sc});
                    }
                    const bool is_cab_name = low.size() >= 4 && low.compare(low.size() - 4, 4, ".cab") == 0;
                    const bool is_large_blob = !decoded_name.empty() && decoded_name[0] != '!' &&
                        static_cast<unsigned char>(decoded_name[0]) >= 32 && ssz >= 65536;
                    if (is_cab_name || is_large_blob) {
                        cab_streams.push_back(StreamEntry{decoded_name, ssec, ssz, is_cab_name ? 100 : 10});
                    }
                }
            }

            std::vector<uint8_t> ministream;
            if (mini_root_sz > 0 && mini_root_sec < fat.size()) {
                ministream = read_fat_chain(mini_root_sec, mini_root_sz);
            }

            auto read_stream = [&](const StreamEntry& se) -> std::vector<uint8_t> {
                if (se.size < mini_cutoff && !ministream.empty() && !minifat.empty()) {
                    std::vector<uint8_t> buf;
                    buf.reserve(static_cast<size_t>(se.size));
                    uint32_t cur = se.start_sec;
                    const size_t max_hops = std::min<size_t>(minifat.size(), static_cast<size_t>(se.size / mini_sz) + 8u);
                    for (size_t hop = 0; hop < max_hops && cur < minifat.size(); ++hop) {
                        const uint64_t moff = static_cast<uint64_t>(cur) * mini_sz;
                        if (moff >= ministream.size()) break;
                        const size_t avail = static_cast<size_t>(std::min<uint64_t>(mini_sz, ministream.size() - moff));
                        const size_t take = static_cast<size_t>(std::min<uint64_t>(avail, se.size - buf.size()));
                        buf.insert(buf.end(), ministream.data() + moff, ministream.data() + moff + take);
                        if (buf.size() >= se.size) break;
                        const uint32_t nxt = minifat[cur];
                        if (nxt >= kDifatSect) break;
                        cur = nxt;
                    }
                    return buf;
                }
                return read_fat_chain(se.start_sec, se.size);
            };

            std::sort(streams.begin(), streams.end(),
                      [](const StreamEntry& a, const StreamEntry& b) { return a.score > b.score; });

            for (const auto& se : streams) {
                if (se.score < 0) continue;
                const auto bytes = read_stream(se);
                if (bytes.size() < 64) continue;
                if (image::is_ico_sig(bytes.data(), bytes.size()) &&
                    image::decode_ico_bytes(bytes.data(), bytes.size(), target_size, out)) {
                    return true;
                }
                if (is_pe_sig(bytes.data(), bytes.size()) &&
                    decode_pe_icon(bytes.data(), bytes.size(), target_size, out)) {
                    return true;
                }
                if (image::is_png_sig(bytes.data(), bytes.size()) &&
                    image::decode_stbi_bytes(bytes.data(), bytes.size(), out, kMaxImageBytes)) {
                    return true;
                }
            }

#ifdef OCAPPS_ENABLE_LIBARCHIVE
            std::sort(cab_streams.begin(), cab_streams.end(),
                      [](const StreamEntry& a, const StreamEntry& b) { return a.score > b.score; });
            for (const auto& ce : cab_streams) {
                const auto bytes = read_stream(ce);
                if (bytes.size() >= 64 && std::memcmp(bytes.data(), "MSCF", 4) == 0 &&
                    decode_libarchive_memory(bytes.data(), bytes.size(), hint_name, target_size, out)) {
                    return true;
                }
            }
#else
            (void)cab_streams;
#endif
            return false;
        }

        int score_candidate_name(std::string_view rel_path, uint64_t size_bytes, const std::string& hint_low) {
            const std::filesystem::path p(rel_path);
            const std::string ext = utils::lower_copy(p.extension().string());
            const std::string fn = utils::lower_copy(p.filename().string());
            const std::string stem = utils::lower_copy(p.stem().string());

            int sc = -1000;
            if (ext == ".exe") sc = 100;
            else if (ext == ".ico") sc = 90;
            else if (ext == ".png") sc = 70;
            else if (ext == ".dll") sc = 20;
            else return -1000;

            if (!hint_low.empty() && stem.find(hint_low) != std::string::npos) sc += 70;
            if (ext == ".ico" || ext == ".png") {
                if (stem == "icon" || stem == "app" || stem == "logo" || stem.find("icon") != std::string::npos) {
                    sc += 25;
                }
            }
            static constexpr const char* kBadTokens[] = {"unins", "updater", "update", "crash", "helper", "redist",
                                                         "vc_redist", "dxsetup", "elevate", "reporter", "launcher"};
            for (const char* bad : kBadTokens) {
                if (fn.find(bad) != std::string::npos) sc -= 140;
            }
            if (ext == ".exe") {
                sc += static_cast<int>(std::min<uint64_t>(25u, size_bytes / (256u * 1024u)));
            }
            const int depth = static_cast<int>(std::count(rel_path.begin(), rel_path.end(), '/')) +
                static_cast<int>(std::count(rel_path.begin(), rel_path.end(), '\\'));
            sc -= depth * 8;
            return sc;
        }

        bool decode_any_blob(const uint8_t* data, size_t n, const std::string& hint_name, int target_size,
                             RgbaImage& out) {
            if (!data || n == 0) return false;
            if (image::is_ico_sig(data, n)) return image::decode_ico_bytes(data, n, target_size, out);
            if (is_pe_sig(data, n)) return decode_pe_icon(data, n, target_size, out);
            if (is_cfbf_sig(data, n)) return decode_msi_icon(data, n, hint_name, target_size, out);
            return image::decode_stbi_bytes(data, n, out, kMaxImageBytes);
        }

        bool decode_zip_icon(const std::filesystem::path& zip_path, const std::string& hint_name, int target_size,
                             RgbaImage& out) {
            mz_zip_archive zip{};
            if (!mz_zip_reader_init_file(&zip, zip_path.string().c_str(), 0)) return false;

            struct ZipCand {
                mz_uint index = 0;
                int score = 0;
            };
            const std::string hint_low = utils::lower_copy(hint_name);
            const mz_uint count = mz_zip_reader_get_num_files(&zip);
            std::vector<ZipCand> cands;

            for (mz_uint i = 0; i < count; ++i) {
                if (mz_zip_reader_is_file_a_directory(&zip, i)) continue;
                mz_zip_archive_file_stat st{};
                if (!mz_zip_reader_file_stat(&zip, i, &st)) continue;
                if (st.m_uncomp_size == 0 || st.m_uncomp_size > kMaxEntryBytes) continue;
                const int sc = score_candidate_name(st.m_filename, st.m_uncomp_size, hint_low);
                if (sc > -500) cands.push_back(ZipCand{i, sc});
            }

            std::sort(cands.begin(), cands.end(), [](const ZipCand& a, const ZipCand& b) { return a.score > b.score; });

            bool ok = false;
            for (const auto& c : cands) {
                size_t sz = 0;
                void* mem = mz_zip_reader_extract_to_heap(&zip, c.index, &sz, 0);
                if (!mem) continue;
                ok = decode_any_blob(static_cast<const uint8_t*>(mem), sz, hint_name, target_size, out);
                mz_free(mem);
                if (ok) break;
            }
            mz_zip_reader_end(&zip);
            return ok;
        }

#ifdef OCAPPS_ENABLE_LIBARCHIVE
        template <typename OpenFn>
        bool decode_libarchive_common(OpenFn open_arc, const std::string& hint_name, int target_size,
                                      bool allow_extensionless, RgbaImage& out) {
            struct ArcCand {
                int score = 0;
                bool fallback = false;
                std::vector<uint8_t> data;
            };
            const std::string hint_low = utils::lower_copy(hint_name);
            constexpr size_t kMaxCands = 6;
            constexpr size_t kMaxTotalBuf = 64u * 1024u * 1024u;
            std::vector<ArcCand> kept;
            size_t total_buffered = 0;

            archive* a = open_arc();
            if (!a) return false;
            archive_entry* ent = nullptr;
            while (archive_read_next_header(a, &ent) == ARCHIVE_OK) {
                const char* pn = archive_entry_pathname(ent);
                const int64_t sz = archive_entry_size(ent);
                int sc = -1000;
                bool is_fb = false;
                if (pn && archive_entry_filetype(ent) == AE_IFREG && sz > 0 &&
                    static_cast<uint64_t>(sz) <= kMaxEntryBytes) {
                    sc = score_candidate_name(pn, static_cast<uint64_t>(sz), hint_low);
                    if (sc <= -500 && allow_extensionless && sz >= 8192 &&
                        std::filesystem::path(pn).extension().empty()) {
                        const std::string low = utils::lower_copy(pn);
                        sc = (!hint_low.empty() && low.find(hint_low) != std::string::npos) ? 50 : 0;
                        is_fb = true;
                    }
                }

                bool want = (sc > -500);
                if (want && kept.size() >= kMaxCands) {
                    auto worst = std::min_element(kept.begin(), kept.end(), [](const ArcCand& x, const ArcCand& y) {
                        if (x.fallback != y.fallback) return x.fallback;
                        return x.score < y.score;
                    });
                    if ((!is_fb && worst->fallback) || (is_fb == worst->fallback && sc > worst->score)) {
                        total_buffered -= worst->data.size();
                        kept.erase(worst);
                    } else {
                        want = false;
                    }
                }
                if (want && total_buffered + static_cast<size_t>(sz) <= kMaxTotalBuf) {
                    std::vector<uint8_t> buf;
                    buf.reserve(static_cast<size_t>(sz));
                    uint8_t chunk[32768];
                    la_ssize_t r = 0;
                    while ((r = archive_read_data(a, chunk, sizeof(chunk))) > 0) {
                        if (buf.size() + static_cast<size_t>(r) > kMaxEntryBytes) {
                            buf.clear();
                            break;
                        }
                        buf.insert(buf.end(), chunk, chunk + r);
                    }
                    if (!buf.empty()) {
                        total_buffered += buf.size();
                        kept.push_back(ArcCand{sc, is_fb, std::move(buf)});
                    }
                } else {
                    archive_read_data_skip(a);
                }
            }
            archive_read_free(a);

            std::sort(kept.begin(), kept.end(), [](const ArcCand& x, const ArcCand& y) {
                if (x.fallback != y.fallback) return !x.fallback;
                return x.score > y.score;
            });
            for (const auto& c : kept) {
                if (decode_any_blob(c.data.data(), c.data.size(), hint_name, target_size, out)) {
                    return true;
                }
            }
            return false;
        }

        bool decode_libarchive_icon(const std::filesystem::path& arc_path, const std::string& hint_name,
                                    int target_size, RgbaImage& out) {
            auto open_arc = [&]() -> archive* {
                archive* a = archive_read_new();
                archive_read_support_filter_all(a);
                archive_read_support_format_all(a);
                if (archive_read_open_filename(a, arc_path.string().c_str(), 16384) != ARCHIVE_OK) {
                    archive_read_free(a);
                    return nullptr;
                }
                return a;
            };
            return decode_libarchive_common(open_arc, hint_name, target_size, false, out);
        }

        bool decode_libarchive_memory(const uint8_t* data, size_t size, const std::string& hint_name, int target_size,
                                      RgbaImage& out) {
            auto open_arc = [&]() -> archive* {
                archive* a = archive_read_new();
                archive_read_support_filter_all(a);
                archive_read_support_format_all(a);
                if (archive_read_open_memory(a, data, size) != ARCHIVE_OK) {
                    archive_read_free(a);
                    return nullptr;
                }
                return a;
            };
            return decode_libarchive_common(open_arc, hint_name, target_size, true, out);
        }
#endif

        bool read_file_bytes(const std::filesystem::path& p, size_t max_bytes, std::vector<uint8_t>& out) {
            std::error_code ec;
            const uint64_t fsz = std::filesystem::file_size(p, ec);
            if (ec || fsz == 0 || fsz > max_bytes) return false;
            std::ifstream in(p, std::ios::binary);
            if (!in) return false;
            out.resize(static_cast<size_t>(fsz));
            in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
            return static_cast<bool>(in);
        }

        bool decode_directory_icon(const std::filesystem::path& dir, const std::string& hint_name, int target_size,
                                   RgbaImage& out) {
            struct DirCand {
                std::filesystem::path path;
                int score = 0;
            };
            const std::string hint_low = utils::lower_copy(hint_name);
            std::vector<DirCand> cands;
            std::error_code ec;

            auto push_file = [&](const std::filesystem::directory_entry& entry) {
                std::error_code item_ec;
                if (!entry.is_regular_file(item_ec) || item_ec) return;
                const uint64_t sz = entry.file_size(item_ec);
                if (item_ec || sz == 0 || sz > kMaxEntryBytes) return;
                const auto rel = std::filesystem::relative(entry.path(), dir, item_ec);
                if (item_ec) return;
                const int sc = score_candidate_name(rel.string(), sz, hint_low);
                if (sc > -500) cands.push_back(DirCand{entry.path(), sc});
            };

            for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                std::error_code item_ec;
                if (entry.is_regular_file(item_ec)) {
                    push_file(entry);
                } else if (entry.is_directory(item_ec)) {
                    std::error_code sub_ec;
                    for (const auto& sub : std::filesystem::directory_iterator(entry.path(), sub_ec)) {
                        push_file(sub);
                    }
                }
            }

            std::sort(cands.begin(), cands.end(), [](const DirCand& a, const DirCand& b) { return a.score > b.score; });
            for (const auto& c : cands) {
                if (decode_pe_icon_file(c.path, target_size, out)) return true;
                std::vector<uint8_t> buf;
                if (read_file_bytes(c.path, kMaxImageBytes, buf) &&
                    decode_any_blob(buf.data(), buf.size(), hint_name, target_size, out)) {
                    return true;
                }
            }
            return false;
        }

        bool write_rgba_png(const std::filesystem::path& out_png, const uint8_t* rgba, int w, int h) {
            size_t png_sz = 0;
            void* png = tdefl_write_image_to_png_file_in_memory_ex(rgba, w, h, 4, &png_sz, 6, MZ_FALSE);
            if (!png || png_sz == 0) {
                if (png) mz_free(png);
                return false;
            }
            std::error_code ec;
            if (out_png.has_parent_path()) {
                std::filesystem::create_directories(out_png.parent_path(), ec);
            }
            const std::filesystem::path tmp = out_png.string() + ".tmp";
            bool ok = false;
            {
                std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
                if (out) {
                    out.write(static_cast<const char*>(png), static_cast<std::streamsize>(png_sz));
                    out.flush();
                    ok = out.good();
                }
            }
            mz_free(png);
            if (!ok) {
                std::filesystem::remove(tmp, ec);
                return false;
            }
            if (!utils::atomic_replace_file(tmp, out_png)) {
                std::filesystem::remove(tmp, ec);
                return false;
            }
            return true;
        }

    } // namespace

    bool extract_to_rgba(const std::filesystem::path& input, RgbaBitmap& out, const ExtractOptions& opts) {
        std::error_code ec;
        if (!std::filesystem::exists(input, ec)) return false;
        const int target = std::clamp(opts.target_size, 16, 256);

        RgbaImage img;
        bool ok = false;

        if (std::filesystem::is_directory(input, ec)) {
            ok = decode_directory_icon(input, opts.hint_name, target, img);
        } else if (std::filesystem::is_regular_file(input, ec)) {
            std::array<uint8_t, 512> head{};
            size_t head_got = 0;
            {
                std::ifstream f(input, std::ios::binary);
                if (!f) return false;
                f.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
                head_got = static_cast<size_t>(f.gcount());
            }
            if (head_got < 4) return false;

            if (is_zip_sig(head.data(), head_got)) {
                ok = decode_zip_icon(input, opts.hint_name, target, img);
            } else if (head_got >= 64 && head[0] == 'M' && head[1] == 'Z') {
                ok = decode_pe_icon_file(input, target, img);
            } else {
                std::vector<uint8_t> buf;
                if (read_file_bytes(input, kMaxEntryBytes, buf)) {
                    ok = decode_any_blob(buf.data(), buf.size(), opts.hint_name, target, img);
                }
            }
#ifdef OCAPPS_ENABLE_LIBARCHIVE
            if (!ok) {
                ok = decode_libarchive_icon(input, opts.hint_name, target, img);
            }
#endif
        }

        if (!ok || img.width <= 0 || img.height <= 0 || img.rgba.empty()) {
            return false;
        }

        out.width = target;
        out.height = target;
        image::resize_fit_square(img, target, out.pixels);
        return true;
    }

    bool save_rgba_png(const RgbaBitmap& bmp, const std::filesystem::path& out_png) {
        if (bmp.width <= 0 || bmp.height <= 0 ||
            bmp.pixels.size() < static_cast<size_t>(bmp.width) * static_cast<size_t>(bmp.height) * 4u) {
            return false;
        }
        return write_rgba_png(out_png, bmp.pixels.data(), bmp.width, bmp.height);
    }

    bool decode_image_file_rgba(const std::filesystem::path& image_path, RgbaBitmap& out) {
        std::vector<uint8_t> buf;
        if (!read_file_bytes(image_path, kMaxImageBytes, buf)) return false;
        RgbaImage img;
        const bool ok = image::is_ico_sig(buf.data(), buf.size())
            ? image::decode_ico_bytes(buf.data(), buf.size(), 64, img)
            : image::decode_stbi_bytes(buf.data(), buf.size(), img, kMaxImageBytes);
        if (!ok || img.width <= 0 || img.height <= 0 || img.rgba.empty()) return false;
        out.width = img.width;
        out.height = img.height;
        out.pixels = std::move(img.rgba);
        return true;
    }

    bool extract_to_png(const std::filesystem::path& input, const std::filesystem::path& out_png,
                        const ExtractOptions& opts) {
        RgbaBitmap bmp;
        if (!extract_to_rgba(input, bmp, opts)) return false;
        return save_rgba_png(bmp, out_png);
    }

} // namespace ocapps::icon_extract
