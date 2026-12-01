/*
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef NIGHTSHADE_UPDATE_ED25519_H
#define NIGHTSHADE_UPDATE_ED25519_H

#include <stddef.h>
#include <openssl/evp.h>

static inline int update_verify_ed25519(void *user, const unsigned char key[32],
                          const unsigned char signature[64], const void *message, size_t length)
{
    int valid = 0;
    EVP_PKEY *public_key = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, NULL, key, 32);
    EVP_MD_CTX *context = EVP_MD_CTX_new();
    (void)user;
    if (public_key != NULL && context != NULL &&
        EVP_DigestVerifyInit(context, NULL, NULL, NULL, public_key) == 1)
        valid =
            EVP_DigestVerify(context, signature, 64, (const unsigned char *)message, length) == 1;
    EVP_MD_CTX_free(context);
    EVP_PKEY_free(public_key);
    return valid;
}

#endif
