/*
 * Copyright (C) 2016 The Android Open Source Project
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

#define LOG_TAG "AudioToolkit"

#include "AudioToolkit.h"

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>

#include <log/log.h>

namespace android {

namespace {

constexpr char kDumpPath[] = "/data/vendor/audiohal/audio_dump/";

constexpr char kTableBase64[64] = {
        'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P',
        'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', 'a', 'b', 'c', 'd', 'e', 'f',
        'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v',
        'w', 'x', 'y', 'z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '+', '/',
};

constexpr int kTableMod[3] = {0, 2, 1};

}  // namespace

size_t Base64_OutputSize(bool bEncode, size_t input_length) {
    size_t output_length = bEncode ? (4 * ((input_length + 2) / 3)) : (input_length / 4 * 3);
    ALOGV("-%s(), bEncode(%d), input_length=%zu, output_length=%zu", __FUNCTION__, bEncode,
          input_length, output_length);
    return output_length;
}

size_t Base64_Encode(const unsigned char* data_input, char* data_encoded, size_t input_length) {
    if (data_encoded == nullptr) {
        return 0;
    }

    size_t output_length = 4 * ((input_length + 2) / 3);
    if (input_length == 0) {
        return output_length;
    }
    if (data_input == nullptr) {
        return 0;
    }

    for (size_t i = 0, j = 0; i < input_length;) {
        uint32_t octet_a = i < input_length ? data_input[i++] : 0;
        uint32_t octet_b = i < input_length ? data_input[i++] : 0;
        uint32_t octet_c = i < input_length ? data_input[i++] : 0;
        uint32_t triple = (octet_a << 16) | (octet_b << 8) | octet_c;

        data_encoded[j++] = kTableBase64[(triple >> 18) & 0x3F];
        data_encoded[j++] = kTableBase64[(triple >> 12) & 0x3F];
        data_encoded[j++] = kTableBase64[(triple >> 6) & 0x3F];
        data_encoded[j++] = kTableBase64[triple & 0x3F];
    }
    for (int i = 0; i < kTableMod[input_length % 3]; i++) {
        data_encoded[output_length - 1 - i] = '-';
    }
    return output_length;
}

char* build_decoding_table() {
    char* decoding_table = new char[256]();
    for (int i = 0; i < 64; i++) {
        decoding_table[static_cast<unsigned char>(kTableBase64[i])] = static_cast<char>(i);
    }
    return decoding_table;
}

void base64_cleanup(char* decoding_table) {
    delete[] decoding_table;
}

size_t Base64_Decode(const char* data_input, unsigned char* data_decoded, size_t input_length) {
    if (input_length == 0 || (input_length % 4 != 0) || data_input == nullptr ||
        data_decoded == nullptr) {
        return 0;
    }

    char* decoding_table = build_decoding_table();

    size_t output_length = input_length / 4 * 3;
    if (data_input[input_length - 1] == '-') {
        output_length--;
    }
    if (data_input[input_length - 2] == '-') {
        output_length--;
    }

    for (size_t i = 0, j = 0; i < input_length;) {
        unsigned char c_a = static_cast<unsigned char>(data_input[i++]);
        unsigned char c_b = static_cast<unsigned char>(data_input[i++]);
        unsigned char c_c = static_cast<unsigned char>(data_input[i++]);
        unsigned char c_d = static_cast<unsigned char>(data_input[i++]);

        uint32_t sextet_a = (c_a == '-') ? 0 : static_cast<unsigned char>(decoding_table[c_a]);
        uint32_t sextet_b = (c_b == '-') ? 0 : static_cast<unsigned char>(decoding_table[c_b]);
        uint32_t sextet_c = (c_c == '-') ? 0 : static_cast<unsigned char>(decoding_table[c_c]);
        uint32_t sextet_d = (c_d == '-') ? 0 : static_cast<unsigned char>(decoding_table[c_d]);

        uint32_t triple = (sextet_a << 18) | (sextet_b << 12) | (sextet_c << 6) | sextet_d;

        if (j < output_length) data_decoded[j++] = (triple >> 16) & 0xFF;
        if (j < output_length) data_decoded[j++] = (triple >> 8) & 0xFF;
        if (j < output_length) data_decoded[j++] = triple & 0xFF;
    }

    base64_cleanup(decoding_table);
    return output_length;
}

status_t AudioToolKit_GetDecodedData(String8 strPara, size_t len, void* ptr) {
    size_t sz_in = strPara.length();
    if (sz_in == 0 || strPara.c_str() == nullptr) {
        return NO_ERROR;
    }

    ALOGD("%s in, len = %zu", __FUNCTION__, len);
    size_t sz_needed = Base64_OutputSize(false, sz_in);
    unsigned char* buf_dec = new unsigned char[sz_needed]();
    size_t sz_dec = Base64_Decode(strPara.c_str(), buf_dec, sz_in);

    // Like stock, this logs for any input shorter than 4 bytes, as sz_needed - 3 wraps.
    if (sz_dec > sz_needed || sz_dec <= sz_needed - 3) {
        ALOGE("%s(), Decode Error!!!after decode (%s), sz_in(%zu), sz_needed(%zu), sz_dec(%zu)",
              __FUNCTION__, buf_dec, sz_in, sz_needed, sz_dec);
    }

    status_t ret = NO_ERROR;
    if (len == 0) {
        ret = atoi(reinterpret_cast<const char*>(buf_dec));
        ALOGD("%s len = 0 ret(%d)", __FUNCTION__, ret);
    } else if (sz_dec >= sizeof(ret) && len == sz_dec - sizeof(ret) && ptr != nullptr) {
        ret = static_cast<status_t>(*buf_dec);
        memcpy(ptr, buf_dec + sizeof(ret), len);
    } else {
        ALOGD("%s decoded buffer isn't right format", __FUNCTION__);
    }

    delete[] buf_dec;
    return ret;
}

String8 base64Encode(const unsigned char* dataInput, size_t inputLength) {
    if (dataInput == nullptr || inputLength == 0) {
        return String8("");
    }

    size_t outputLength = Base64_OutputSize(true, inputLength);
    char* bufEnc = new char[outputLength + 1]();
    size_t encSize = Base64_Encode(dataInput, bufEnc, inputLength);
    if (encSize == 0) {
        ALOGW("%s(), Encode Error!!!after encode (%s), inputLength(%zu), outputLength(%zu), encSize(%zu)",
              __FUNCTION__, bufEnc, inputLength, outputLength, encSize);
    }

    String8 encStr(bufEnc, encSize);
    delete[] bufEnc;
    return encStr;
}

unsigned char* base64Decode(String8 encStr, size_t* decSize) {
    size_t encSize = encStr.length();
    // Like stock, *decSize is left alone for an empty string.
    if (encSize == 0 || encStr.c_str() == nullptr || decSize == nullptr) {
        return nullptr;
    }

    *decSize = Base64_OutputSize(false, encSize);
    unsigned char* decBuffer = new unsigned char[(*decSize) + 1]();
    *decSize = Base64_Decode(encStr.c_str(), decBuffer, encSize);
    if (*decSize == 0) {
        ALOGW("%s(), Decode Error!!!after decode (%p), encSize(%zu), decodeSize(%zu)",
              __FUNCTION__, decBuffer, encSize, *decSize);
        delete[] decBuffer;
        decBuffer = nullptr;
    }
    return decBuffer;
}

String8 getAudioHalDumpFileList() {
    String8 fileList("");
    struct dirent** nameList = nullptr;
    int total = scandir(kDumpPath, &nameList, nullptr, alphasort);
    if (total < 0) {
        return fileList;
    }

    for (int i = 0; i < total; i++) {
        const char* name = nameList[i]->d_name;
        if (strcmp(name, ".") != 0 && strcmp(name, "..") != 0) {
            String8 fileName(name);
            String8 filePath = String8(kDumpPath) + fileName;
            struct stat fileStat = {};
            int retStat = stat(filePath.c_str(), &fileStat);
            if (retStat < 0) {
                ALOGE("%s(), stat() error!, retStat = %d, filePath = %s, fileName = %s",
                      __FUNCTION__, retStat, filePath.c_str(), fileName.c_str());
            } else {
                String8 fileSize(std::to_string(fileStat.st_size).c_str());
                if (fileList.empty()) {
                    fileList = fileName + String8(",") + fileSize;
                } else {
                    fileList = fileList + String8(",") + fileName + String8(",") + fileSize;
                }
            }
        }
        free(nameList[i]);
    }
    free(nameList);

    return fileList;
}

size_t readAudioHalDumpFileContent(char* fileName, unsigned char** buf, size_t readFrom,
                                   size_t readSize) {
    if (fileName == nullptr || buf == nullptr) {
        return 0;
    }

    String8 filePath = String8(kDumpPath) + fileName;
    if (readSize == 0) {
        ALOGW("%s(), readSize = 0\n", __FUNCTION__);
        return 0;
    }

    size_t encSize = 0;
    char* bufEnc = nullptr;
    FILE* fp = fopen(filePath.c_str(), "rb");
    if (fp != nullptr) {
        unsigned char* buffer = new unsigned char[readSize];
        if (fseek(fp, static_cast<long>(readFrom), SEEK_SET) != 0) {
            ALOGW("%s(), fseek Error!!!", __FUNCTION__);
        }
        size_t actualRead = fread(buffer, 1, readSize, fp);
        if (actualRead == 0) {
            ALOGD("%s(), fread Error!!! input size(%zu)", __FUNCTION__, actualRead);
        }

        size_t outputLength = Base64_OutputSize(true, actualRead);
        bufEnc = new char[outputLength + 1]();
        encSize = Base64_Encode(buffer, bufEnc, actualRead);
        if (encSize == 0) {
            delete[] bufEnc;
            bufEnc = nullptr;
            ALOGW("%s(), Encode Error!!! input size(%zu), encSize(%zu)", __FUNCTION__, actualRead,
                  encSize);
        }

        delete[] buffer;
        if (fclose(fp) != 0) {
            ALOGE("%s(), fclose file (%s) error", __FUNCTION__, filePath.c_str());
        }
    } else {
        ALOGW("%s(), fopen fail (file = %s, fp = %p)\n", __FUNCTION__, filePath.c_str(), fp);
    }

    *buf = reinterpret_cast<unsigned char*>(bufEnc);
    return encSize;
}

bool delAudioHalDumpFile(const char* fileName) {
    if (fileName == nullptr) {
        return false;
    }
    String8 filePath = String8(kDumpPath) + "/" + fileName;
    int ret = remove(filePath.c_str());
    if (ret == 0) {
        ALOGD("%s(), Remove file %s\n", __FUNCTION__, filePath.c_str());
    } else {
        ALOGW("%s(), Remove file %s fail (errno = %d)\n", __FUNCTION__, filePath.c_str(), errno);
    }
    return true;
}

}  // namespace android
