#include <stddef.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincrypt.h>

int mbedtls_hardware_poll(void* data, unsigned char* output, size_t len, size_t* olen);

int mbedtls_hardware_poll(void* data, unsigned char* output, size_t len, size_t* olen)
{
    (void)data;
    if (olen != NULL)
    {
        *olen = 0;
    }
    if (output == NULL || len == 0)
    {
        return 0;
    }

    HCRYPTPROV provider = 0;
    if (!CryptAcquireContextA(&provider, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT | CRYPT_SILENT))
    {
        if (!CryptAcquireContextA(&provider, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT))
        {
            return -1;
        }
    }

    const BOOL ok = CryptGenRandom(provider, (DWORD)len, output);
    CryptReleaseContext(provider, 0);
    if (!ok)
    {
        return -1;
    }

    if (olen != NULL)
    {
        *olen = len;
    }
    return 0;
}
#endif
