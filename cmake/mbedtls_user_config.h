#ifndef OCAPPS_MBEDTLS_USER_CONFIG_H
#define OCAPPS_MBEDTLS_USER_CONFIG_H

#undef MBEDTLS_NET_C
#undef MBEDTLS_SSL_SRV_C
#undef MBEDTLS_AESNI_C
#undef MBEDTLS_PADLOCK_C

#ifdef _WIN32
/* Use CryptGenRandom (entropy_win32.c) instead of bcrypt.dll */
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT
#endif

#endif
