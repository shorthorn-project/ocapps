#ifndef OCAPPS_WIN32_CRT_COMPAT_H
#define OCAPPS_WIN32_CRT_COMPAT_H

#include <errno.h>
#include <stdio.h>

#ifdef _TRUNCATE
#undef _TRUNCATE
#endif

static inline errno_t ocapps_wfopen_s(FILE** out, const wchar_t* path, const wchar_t* mode)
{
    if (!out || !path || !mode)
    {
        return EINVAL;
    }
    *out = _wfopen(path, mode);
    return (*out != NULL) ? 0 : (errno ? errno : ENOENT);
}

static inline errno_t ocapps_wfreopen_s(FILE** out, const wchar_t* path, const wchar_t* mode, FILE* stream)
{
    if (!out || !path || !mode || !stream)
    {
        return EINVAL;
    }
    *out = _wfreopen(path, mode, stream);
    return (*out != NULL) ? 0 : (errno ? errno : ENOENT);
}

#define _wfopen_s ocapps_wfopen_s
#define _wfreopen_s ocapps_wfreopen_s

#endif
