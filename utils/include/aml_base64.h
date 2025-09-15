/*
 * Copyright (C) 2024 Amlogic Corporation.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef AML_BASE64_H
#define AML_BASE64_H

#include <stdint.h>
#include <log/log.h>
#include <stdlib.h>
#include <string.h>

static const char base64_table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int32_t get_base64_encode_len(int32_t input_length) {
    return 4 * ((input_length + 2) / 3) + 1;
}

static int32_t get_base64_decode_len(const char *input, int32_t input_length) {
    int output_len = input_length / 4 * 3;
    if (input_length > 0 && input[input_length - 1] == '=') output_len--;
    if (input_length > 1 && input[input_length - 2] == '=') output_len--;
    return output_len;
}

static int32_t base64_encode(const char* input, int32_t input_length, char **output, int32_t *output_length) {
    int32_t enc_len = get_base64_encode_len(input_length);
    if (!input || !input_length || !output || !output_length) {
        ALOGE("%s parameters invalid", __func__);
        return -1;
    }

    // ALOGD("%s input_length = %d start dump", __func__, input_length);
    // for (int i=0; i < input_length; i++) {
    //     ALOGI("%s input data[%d] = %d", __func__, i, input[i]);
    // }

    *output = (char *)malloc(enc_len + 32);
    if (!*output) {
        ALOGE("%s malloc failed", __func__);
        return -1;
    }
    *output_length = enc_len;
    char * enc_buf = *output;

    int i = 0;
    int j = 0;
    for (i; i < input_length; i += 3) {
        int val = (input[i] << 16);
        if (i + 1 < input_length) {
            val |= (input[i + 1] << 8);
        }
        if (i + 2 < input_length) {
            val |= input[i + 2];
        }

        enc_buf[j++] = base64_table[(val >> 18) & 0x3F];
        enc_buf[j++] = base64_table[(val >> 12) & 0x3F];
        enc_buf[j++] = (i + 1 < input_length) ? base64_table[(val >> 6) & 0x3F] : '=';
        enc_buf[j++] = (i + 2 < input_length) ? base64_table[val & 0x3F] : '=';
    }
    enc_buf[j] = '\0';
    return 0;
}

static int32_t base64_decode(const char* input, int32_t input_length, char **output, int32_t *output_length) {
    if (!input || !input_length || !output || !output_length) {
        ALOGE("%s input param invalid", __func__);
        return -1;
    }
    if (input_length % 4 != 0) {
        ALOGE("%s input length not a multiple of 4", __func__);
        return -1;
    }

    int32_t decode_len = get_base64_decode_len(input, input_length);
    *output = (char *)malloc(decode_len + 32);
    if (!*output) {
        ALOGE("%s malloc failed", __func__);
        return -1;
    }
    *output_length = decode_len;

    ALOGI("%s input_length = %d, output_len = %d output:%p", __func__, input_length, *output_length, *output);

    unsigned char* decoded_data = (unsigned char*)*output;

    unsigned char decoding_table[256];
    memset(decoding_table, 0xFF, 256);
    for (int i = 0; i < 64; i++) {
        decoding_table[(unsigned char)base64_table[i]] = i;
    }

    for (int i = 0, j = 0; i < input_length;) {
        unsigned char a = input[i] == '=' ? 0 & i++ : decoding_table[(unsigned char)input[i++]];
        unsigned char b = input[i] == '=' ? 0 & i++ : decoding_table[(unsigned char)input[i++]];
        unsigned char c = input[i] == '=' ? 0 & i++ : decoding_table[(unsigned char)input[i++]];
        unsigned char d = input[i] == '=' ? 0 & i++ : decoding_table[(unsigned char)input[i++]];

        if (a == 0xFF || b == 0xFF || c == 0xFF || d == 0xFF) {
            return -1;
        }

        uint32_t triple = (a << 3 * 6) | (b << 2 * 6) | (c << 1 * 6) | (d << 0 * 6);

        if (j < *output_length) decoded_data[j++] = (unsigned char)((triple >> 2 * 8) & 0xFF);
        if (j < *output_length) decoded_data[j++] = (unsigned char)((triple >> 1 * 8) & 0xFF);
        if (j < *output_length) decoded_data[j++] = (unsigned char)((triple >> 0 * 8) & 0xFF);
    }

    // ALOGI("%s decode success, output_len = %d", __func__, *output_length);
    // for (int i=0; i < decode_len; i++) {
    //     ALOGI("%s decode data[%d] = %d", __func__, i, decoded_data[i]);
    // }
    return 0;
}

#endif // AML_BASE64_