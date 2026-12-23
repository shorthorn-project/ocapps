#pragma once

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include "ocapps/core/installer.hpp"

namespace ocapps::cli {

    class ConsoleProgress {
    public:
        void on_download(uint64_t done, uint64_t total) {
            const auto now = std::chrono::steady_clock::now();
            if (!dl_active_) {
                dl_active_ = true;
                start_ = now;
                last_draw_ = now - std::chrono::milliseconds(200);
                initial_done_ = done;
            } else if (done < initial_done_) {
                initial_done_ = done;
                start_ = now;
            }
            last_done_ = done;
            last_total_ = total;

            const auto since_draw = std::chrono::duration_cast<std::chrono::milliseconds>(now - last_draw_).count();
            const bool finished = (total > 0 && done >= total);
            if (finished && finished_drawn_) {
                return;
            }
            if (!finished && since_draw < 100) {
                return;
            }
            if (finished) finished_drawn_ = true;
            last_draw_ = now;
            draw_bar(done, total, now);
        }

        void on_stage(installer::Stage stage, uint64_t done, uint64_t total) {
            if (stage == installer::Stage::Downloading) {
                on_download(done, total);
                return;
            }
            end_download_line();
            if (stage == last_stage_) {
                return;
            }
            last_stage_ = stage;
            switch (stage) {
            case installer::Stage::Verifying:
                std::fputs("  Verifying SHA-256...\n", stdout);
                break;
            case installer::Stage::Extracting:
                std::fputs("  Extracting archive...\n", stdout);
                break;
            case installer::Stage::Installing:
                std::fputs("  Running installer...\n", stdout);
                break;
            case installer::Stage::ApplyingOca:
                std::fputs("  Applying OCA settings...\n", stdout);
                break;
            default:
                break;
            }
            std::fflush(stdout);
        }

        void finish() { end_download_line(); }

        ~ConsoleProgress() { end_download_line(); }

    private:
        static std::string fmt_bytes(uint64_t b) {
            char buf[32]{};
            if (b >= 1024u * 1024u) {
                std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(b) / (1024.0 * 1024.0));
            } else if (b >= 1024u) {
                std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(b) / 1024.0);
            } else {
                std::snprintf(buf, sizeof(buf), "%u B", static_cast<unsigned>(b));
            }
            return buf;
        }

        void draw_bar(uint64_t done, uint64_t total, std::chrono::steady_clock::time_point now) {
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - start_).count();
            const uint64_t delta = (done > initial_done_) ? (done - initial_done_) : 0u;
            const uint64_t bps = (ms > 0) ? (delta * 1000u / static_cast<uint64_t>(ms)) : 0u;
            const std::string speed = fmt_bytes(bps) + "/s";
            if (total > 0) {
                const uint64_t pct = (done >= total) ? 100u : (done * 100u / total);
                const size_t filled = static_cast<size_t>((pct * 20u) / 100u);
                std::string bar(20, '-');
                for (size_t i = 0; i < filled && i < 20; ++i) bar[i] = '#';
                std::printf("\r  Downloading: [%s] %3u%% (%s / %s, %s)   ", bar.c_str(), static_cast<unsigned>(pct),
                            fmt_bytes(done).c_str(), fmt_bytes(total).c_str(), speed.c_str());
            } else {
                std::printf("\r  Downloading: %s (%s)   ", fmt_bytes(done).c_str(), speed.c_str());
            }
            std::fflush(stdout);
            line_dirty_ = true;
        }

        void end_download_line() {
            if (!dl_active_) {
                return;
            }
            if (!finished_drawn_ && (last_done_ > 0 || last_total_ > 0)) {
                draw_bar(last_done_, last_total_, std::chrono::steady_clock::now());
            }
            if (line_dirty_) {
                std::fputc('\n', stdout);
                std::fflush(stdout);
                line_dirty_ = false;
            }
            dl_active_ = false;
            finished_drawn_ = false;
        }

        bool dl_active_ = false;
        bool line_dirty_ = false;
        bool finished_drawn_ = false;
        uint64_t initial_done_ = 0;
        uint64_t last_done_ = 0;
        uint64_t last_total_ = 0;
        installer::Stage last_stage_ = installer::Stage::Done;
        std::chrono::steady_clock::time_point start_{};
        std::chrono::steady_clock::time_point last_draw_{};
    };

} // namespace ocapps::cli
