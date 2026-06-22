/*
 * Copyright (C) 2017 Amlogic Corporation.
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

#ifndef _DOLBY_LIB_API_H_
#define _DOLBY_LIB_API_H_

#if ANDROID_PLATFORM_SDK_VERSION > 29
#ifdef MS12_V24_ENABLE
#define DOLBY_MS12_LIB_PATH_A "/odm/lib/ms12/libdolbyms12.so"
#else
#define DOLBY_MS12_LIB_PATH_A "/odm/lib/libdolbyms12.so"
#endif
#define DOLBY_DCV_LIB_PATH_OEM "/oem/lib/libHwAudio_dcvdec.so"
#define DOLBY_DCV_LIB_PATH_A "/odm/lib/libHwAudio_dcvdec.so"
#define DOLBY_DCV_LIB64_PATH_A "/odm/lib64/libHwAudio_dcvdec.so"
#define DTS_HD_LIB_PATH_A "/odm/lib/libHwAudio_dtshd.so"
#define DTS_HD_LIB64_PATH_A "/odm/lib64/libHwAudio_dtshd.so"
#define DTS_X_LIB_PATH_A  "/odm/lib/libHwAudio_dtsx.so"
#define DTS_X_LIB64_PATH_A  "/odm/lib64/libHwAudio_dtsx.so"
#define MPEGH_LIB_PATH_A "/odm/lib/libcdkMpeghDecoder.so"
#define MPEGH_LIB64_PATH_A "odm/lib64/libcdkMpeghDecoder.so"
#else
#define DOLBY_MS12_LIB_PATH_A "/vendor/lib/libdolbyms12.so"
#define DOLBY_DCV_LIB_PATH_A "/vendor/lib/libHwAudio_dcvdec.so"
#define DTS_HD_LIB_PATH_A "/vendor/lib/libHwAudio_dtshd.so"
#define DTS_X_LIB_PATH_A  "/vendor/lib/libHwAudio_dtsx.so"
#endif

#define DOLBY_TUNING_DAT "/vendor/etc/ms12_tuning.dat"
#define DOLBY_TUNING_DAT_V28 "/vendor/etc/ms12_tuning_v28.dat"

//example command: -sconf ag_test_profiling_msnext_usecases_fdp_off_num_ros_10_0.tsconf
#define FLEXR_STREAM_CONFIG "/vendor/etc/fdp_off_num_ros_8_0.tsconf"
//example command: -dconf ag_test_profiling_msnext_usecases_fdp_on_num_ros_10_0.tdconf
#define FLEXR_DEVICE_CONFIG "/vendor/etc/fdp_on_num_ros_8_0.tdconf"

/** Dolby Lib Type used in Current System */
typedef enum eDolbyLibType {
    eDolbyNull  = 0,
    eDolbyDcvLib  = 1,
    eDolbyMS12Lib = 2,
} eDolbyLibType_t;

/** ms12 version used in Current System */
typedef enum eDolbyMS12DevVersion {
    eDolbyMS12_VNull = 0,
    eDolbyMS12_V1 = 1,
    eDolbyMS12_V242 = 2,
    eDolbyMS12_V282 = 3,
} eDolbyMS12Version_t;

/** DTS decoder version used in Current System */
typedef enum eDTSLibType {
    eDTSNull  = 0,
    eDTSHDLib = 1,
    eDTSXLib  = 2,
} eDTSLibType_t;

/*
 *@brief define enum for aml so type
 */
typedef enum aml_so_type {
    AML_SO_TYPE_NONE = 0,
    AML_SO_TYPE_32bit,
    AML_SO_TYPE_64bit,

    AML_SO_TYPE_MAX = 0x0f,
}aml_so_type_t;

typedef struct aml_ms12_version {
    const char *dev_version;
    const char *version;
    eDolbyMS12Version_t eDevVersion;
    eDolbyLibType_t eVersionType;
    int share_type;
} aml_ms12_version_t;

enum eDolbyLibType detect_dolby_lib_type(void);
eDTSLibType_t detect_dts_lib_type(void);
int dolby_lib_decode_enable(eDolbyLibType_t lib_type);
int dts_lib_decode_enable();
int mpegh_lib_decode_enable();
char * get_ms12_path (void);
/*
 *@brief get ms12 dap init mode value
 */
int get_ms12_dap_init_mode(bool is_tv);

/*
 *@brief check that the MS12 Tuning dat is existing or not.
 */
bool is_ms12_tuning_dat_in_dut();

void release_dolby_dev();

aml_ms12_version_t *get_dolby_lib_version(void);

//available in Dolby MS12 V2.8
bool is_ms12_flexr_sconf_in_dut();
bool is_ms12_flexr_dconf_in_dut();

#endif //_DOLBY_LIB_API_H_
