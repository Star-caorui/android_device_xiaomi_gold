/*
 * Copyright (C) 2021 The Android Open Source Project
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

#ifndef _RAT_CONFIG_H_
#define _RAT_CONFIG_H_

#ifdef __cplusplus
extern "C" {
#endif

int RatConfig_isC2kSupported(void);
int RatConfig_isLteFddSupported(void);
int RatConfig_isLteTddSupported(void);
int RatConfig_isWcdmaSupported(void);
int RatConfig_isTdscdmaSupported(void);
int RatConfig_isGsmSupported(void);
int RatConfig_isNrSupported(void);

#ifdef __cplusplus
}
#endif

#endif
