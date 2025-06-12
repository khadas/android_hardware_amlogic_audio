/*
* Copyright (C) 2022 The Android Open Source Project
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

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <sys/mman.h>
#define LOG_TAG "AmlAidlEffectBuffer"
//#define LOG_NDEBUG 0

#include <cutils/ashmem.h>
#include <utils/Log.h>

#include "amleffect/AmlAidlEffectBuffer.h"

using ndk::ScopedFileDescriptor;

namespace aidl::android::hardware::audio::effect {

// static
status_t AmlAidlEffectBuffer::allocate(size_t size, sp<EffectBufferHalInterface>* buffer) {
    return mirror(nullptr, size, buffer);
}

// static
status_t AmlAidlEffectBuffer::mirror(void* external, size_t size, sp<EffectBufferHalInterface>* buffer) {
    sp<AmlAidlEffectBuffer> tempBuffer = new AmlAidlEffectBuffer(size);
    status_t status = tempBuffer.get()->init();
    if (status != ::android::OK) {
        ALOGE("%s init failed %d", __func__, status);
        return status;
    }

    tempBuffer->setExternalData(external);
    *buffer = tempBuffer;
    return ::android::OK;
}

AmlAidlEffectBuffer::AmlAidlEffectBuffer(size_t size)
    : mBufferSize(size),
    mFrameCountChanged(false),
    mExternalData(nullptr),
    mAudioBuffer{0, {nullptr}} {
}

AmlAidlEffectBuffer::~AmlAidlEffectBuffer() {
    if (mAudioBuffer.raw) free(mAudioBuffer.raw);
}

status_t AmlAidlEffectBuffer::init() {
    if (0 != posix_memalign(&mAudioBuffer.raw, 32, mBufferSize)) {
        return ::android::NO_MEMORY;
    }

    return ::android::OK;
}

audio_buffer_t* AmlAidlEffectBuffer::audioBuffer() {
    return &mAudioBuffer;
}

void* AmlAidlEffectBuffer::externalData() const {
    return mExternalData;
}

void AmlAidlEffectBuffer::setFrameCount(size_t frameCount) {
    mAudioBuffer.frameCount = frameCount;
    mFrameCountChanged = true;
    //ALOGD("%s() frameCount:%d", __func__, mAudioBuffer.frameCount);
}

bool AmlAidlEffectBuffer::checkFrameCountChange() {
    bool result = mFrameCountChanged;
    mFrameCountChanged = false;
    return result;
}

void AmlAidlEffectBuffer::setExternalData(void* external) {
    mExternalData = external;
}

void AmlAidlEffectBuffer::update() {
    update(mBufferSize);
}

void AmlAidlEffectBuffer::commit() {
    commit(mBufferSize);
}

void AmlAidlEffectBuffer::copy(void* dst, const void* src, size_t n) const {
    if (!dst || !src) {
        return;
    }
    std::memcpy(dst, src, std::min(n, mBufferSize));
}

void AmlAidlEffectBuffer::update(size_t n) {
    copy(mAudioBuffer.raw, mExternalData, n);
}

void AmlAidlEffectBuffer::commit(size_t n) {
    copy(mExternalData, mAudioBuffer.raw, n);
}

} // namespace effect
