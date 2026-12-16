/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.mediatek.hardware.videotelephony;

import android.hardware.common.fmq.MQDescriptor;
import android.hardware.common.fmq.SynchronizedReadWrite;

@VintfStability
interface IVideoTelephony {
    int configureFmqMode(in int mode);
    MQDescriptor<byte, SynchronizedReadWrite> configureFmqSyncRead();
    MQDescriptor<byte, SynchronizedReadWrite> configureFmqSyncWrite();
}
