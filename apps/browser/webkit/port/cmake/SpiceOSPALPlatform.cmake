list(APPEND PAL_SOURCES
    crypto/openssl/CryptoDigestOpenSSL.cpp
    system/Sound.cpp
)
list(APPEND PAL_LIBRARIES OpenSSL::Crypto)
