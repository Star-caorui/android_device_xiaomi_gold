/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "DpFramework.h"

bool DpBlitStream::queryHWSupport(uint32_t, uint32_t, uint32_t, uint32_t, int32_t, DP_COLOR_ENUM,
                                  DP_COLOR_ENUM, DpPqParam*, DpRect*) {
    return false;
}

DpBlitStream::DpBlitStream() : m_PrePadding{}, m_rotation(0), m_frameChange(false),
                               m_flipStatus(false), m_PostPadding{} {}

DpBlitStream::~DpBlitStream() = default;

DP_STATUS_ENUM DpBlitStream::setSrcBuffer(void**, void**, uint32_t*, uint32_t) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpBlitStream::setSrcBuffer(int32_t, uint32_t*, uint32_t) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpBlitStream::setSrcConfig(int32_t, int32_t, DP_COLOR_ENUM, DpInterlaceFormat,
                                          DpRect*) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpBlitStream::setSrcConfig(int32_t, int32_t, int32_t, int32_t, DP_COLOR_ENUM,
                                          DP_PROFILE_ENUM, DpInterlaceFormat, DpRect*, DpSecure,
                                          bool) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpBlitStream::setDstBuffer(void**, void**, uint32_t*, uint32_t) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpBlitStream::setDstBuffer(int32_t, uint32_t*, uint32_t) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpBlitStream::setDstConfig(int32_t, int32_t, DP_COLOR_ENUM, DpInterlaceFormat,
                                          DpRect*) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpBlitStream::setDstConfig(int32_t, int32_t, int32_t, int32_t, DP_COLOR_ENUM,
                                          DP_PROFILE_ENUM, DpInterlaceFormat, DpRect*, DpSecure,
                                          bool) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpBlitStream::setPQParameter(const DpPqParam&) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpBlitStream::invalidate(struct timeval*) {
    return DP_STATUS_RETURN_SUCCESS;
}

DpAsyncBlitStream::DpAsyncBlitStream() : m_Opaque{} {}

DpAsyncBlitStream::~DpAsyncBlitStream() = default;

DP_STATUS_ENUM DpAsyncBlitStream::createJob(uint32_t& jobID, int32_t& fence) {
    jobID = 0;
    fence = -1;
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setConfigBegin(uint32_t) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setSrcBuffer(int32_t, uint32_t*, uint32_t, int32_t) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setSrcConfig(int32_t, int32_t, DP_COLOR_ENUM, DpInterlaceFormat,
                                               uint32_t, uint32_t) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setSrcConfig(int32_t, int32_t, int32_t, int32_t, DP_COLOR_ENUM,
                                               DP_PROFILE_ENUM, DpInterlaceFormat, DpSecure, bool,
                                               uint32_t, DpColorDesc*, uint32_t) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setSrcCrop(uint32_t, DpRect) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setDstBuffer(uint32_t, int32_t, uint32_t*, uint32_t, int32_t) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setDstConfig(uint32_t, int32_t, int32_t, DP_COLOR_ENUM,
                                               DpInterlaceFormat, DpRect*, uint32_t) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setDstConfig(uint32_t, int32_t, int32_t, int32_t, int32_t,
                                               DP_COLOR_ENUM, DP_PROFILE_ENUM, DpInterlaceFormat,
                                               DpRect*, DpSecure, bool, uint32_t, int32_t,
                                               DpColorDesc*) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setConfigEnd() {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setRotate(uint32_t, int32_t) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setFlip(uint32_t, int) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setOrientation(uint32_t, uint32_t) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setPQParameter(uint32_t, const DpPqParam&) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::setUser(uint32_t) {
    return DP_STATUS_RETURN_SUCCESS;
}

DP_STATUS_ENUM DpAsyncBlitStream::invalidate(struct timeval*) {
    return DP_STATUS_RETURN_SUCCESS;
}
