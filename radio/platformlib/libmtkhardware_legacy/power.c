/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <hardware_legacy/power.h>

int mtk_acquire_wake_lock(const char* id) {
    return acquire_wake_lock(PARTIAL_WAKE_LOCK, id);
}

int mtk_release_wake_lock(const char* id) {
    return release_wake_lock(id);
}
