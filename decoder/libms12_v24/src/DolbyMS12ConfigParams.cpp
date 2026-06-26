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

#define LOG_TAG "audio_hw_decoder_ms12v2"
// #define LOG_NDEBUG 0
// #define LOG_NALOGV 0

#include <utils/Log.h>
#include <stdio.h>
#include <string.h>
#include <sstream>
#include <stdlib.h>
#include <stdbool.h>
#include <system/audio.h>
#include <utils/String8.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <cutils/properties.h>

//#include <media/AudioSystem.h>

#include "DolbyMS12ConfigParams.h"
#include "aml_malloc_debug.h"
#include "aml_android_utils.h"


namespace android
{

#define MAX_ARGC 100
#define MAX_ARGV_STRING_LEN 256

//here the file path is fake
//@@pcm [main pcm sounds]
#define DEFAULT_MAIN_PCM_FILE_NAME "/data/main48000Hz.wav"
//@@pcm [application sounds]
#define DEFAULT_APPLICATION_PCM_FILE_NAME "/data/app48000Hz.wav"
//@@pcm [system sounds]
#define DEFAULT_SYSTEM_PCM_FILE_NAME "/data/system48000Hz.wav"
//@@pcm [ott sounds]
#define DEFAULT_OTT_PCM_FILE_NAME "/data/ott48000Hz.wav"
//@@HE-AAC input file
#define DEFAULT_MAIN_HEAAC_LOAS_FILE_NAME "/data/main.loas"
#define DEFAULT_ASSOCIATE_HEAAC_LOAS_FILE_NAME "/data/associate.loas"
#define DEFAULT_MAIN_HEAAC_ADTS_FILE_NAME "/data/main.adts"
#define DEFAULT_ASSOCIATE_HEAAC_ADTS_FILE_NAME "/data/associate.adts"

//@@@DDPlus input file
#define DEFAULT_MAIN_DDP_FILE_NAME "/data/main.ac3"
#define DEFAULT_ASSOCIATE_DDP_FILE_NAME "/data/associate.ac3"

//@@@MAT input file
#define DEFAULT_MAIN_MAT_FILE_NAME "/data/main.mat"
#define DEFAULT_ASSOCIATE_MAT_FILE_NAME "/data/associate.wav"
//@@@MLP input file
#define DEFAULT_MAIN_MLP_FILE_NAME "/data/main.mlp"
//@@@AC4 input file
#define DEFAULT_MAIN_AC4_FILE_NAME "/data/main.ac4"

#define DEFAULT_OUTPUT_PCM_MULTI_FILE_NAME "/data/outputmulti.wav"
#define DEFAULT_OUTPUT_PCM_DOWNMIX_FILE_NAME "/data/outputdownmix.wav"
#define DEFAULT_OUTPUT_DAP_FILE_NAME "/data/outputdap.wav"
#define DEFAULT_OUTPUT_DD_FILE_NAME "/data/output.ac3"
#define DEFAULT_OUTPUT_DDP_FILE_NAME "/data/output.ec3"
#define DEFAULT_OUTPUT_MAT_FILE_NAME "/data/output.mat"
#define DEFAULT_SOUNDS_CHANNEL_CONFIGURATION 2//means 2/0 (L, R)

//DRC Mode
#define DRC_MODE_BIT  0
#define DRC_HIGH_CUT_BIT 3
#define DRC_LOW_BST_BIT 16

//dap leveler
#define MAX_DAP_LEVELER 10
#define MIN_DAP_LEVELER 0

//dap init mode
#define DAP_CONTENT_PROC_MODE 1
#define DAP_CONTENT_PROC_DEVICE_PROC_MODE 2

DolbyMS12ConfigParams::DolbyMS12ConfigParams():
    // mDolbyMS12GetOutProfile(NULL)
    // ,
    mParamNum(0)
    ,mRuntimeParamNum(0)
    ,mCodecParamNum(0)
    ,mEncParamNum(0)
    , mAudioOutFlags(AUDIO_OUTPUT_FLAG_NONE)
    , mAudioStreamOutFormat(AUDIO_FORMAT_PCM_16_BIT)
    // , mAudioSteamOutDevices(AUDIO_DEVICE_OUT_SPEAKER)
    , mDolbyMS12OutChannelMask{AUDIO_CHANNEL_OUT_STEREO,
                               AUDIO_CHANNEL_OUT_STEREO,
                               AUDIO_CHANNEL_OUT_STEREO,
                               AUDIO_CHANNEL_OUT_STEREO,
                               AUDIO_CHANNEL_OUT_STEREO}
    , mDolbyMS12OutConfig(MS12_OUTPUT_MASK_DD)
    , mDolbyMS12OutSampleRate(48000)
    , mConfigParams(NULL)
    , mRuntimeConfigParams(NULL)
    , mCodecConfigParams(NULL)
    , mEncConfigParams(NULL)
    // , mMultiOutputFlag(true)
    , mDRCBoost(100)
    , mDRCCut(100)
    , mDRCBoostStereo(100)
    , mDRCCutStereo(100)
    , mMainFlags(true)
    //, mMainFlags(false) // always have mMainFlags on? zz
    , mAppSoundFlags(false)
    , mSystemSoundFlags(false)
    , mDAPInitMode(0)
    , mDAPVirtualBassEnable(0)
    , mDBGOut(0)
    , mDRCModesOfDownmixedOutput(0)
    , mDAPDRCMode(0)
    , mDownmixMode(1)//Dolby HEAAC decoder, for DTG Downmix Lo/Ro request.
    , mEvaluationMode(0)
    , mDonwnmix71PCMto51(0)
    , mLockingChannelModeENC(0)//Encoder Channel Mode Locking Mode as 5.1
    , mRISCPrecisionFlag(1)
    , mDualMonoReproMode(0)
    , mVerbosity(2)
    , mOutputBitDepth(16)//use 16 bit per sample for not support 32bit ms12 lib
    // Temporary disable 32 bit now, audiohal pipeline is not totally ready.
    , mOutputBitDepth2(16)//use 32 bit per sample for support 32bit ms12 lib
    , mAssociatedAudioMixing(1)
    , mSystemAPPAudioMixing(1)
    , mUserControlVal(0)

    //DDPLUS SWITCHES
    , mCompressorProfile(0)

    //HE-AAC SWITCHES
    , mAssocInstance(0)/* Error restricting associated instance to 2 channels (-as: 0,1) */
    , mDefDialnormVal(108)
    , mDualMonoreproductionMode(0)
    , mAribChannelMappingFlag(0)

    //AC4 SWITCHES
    , mAC4Lang("")
    , mAC4Lang2("")
    , mAC4Ac(1)
    , mAC4Pat(1)
    , mAC4PresGroupIdx(-1)
    , mAC4De(0)
    , mAC4ShortProgId(-1)

    //DAP SWITCHES (device specific)
    , mDAPTuningFile(DEFAULT_DAP_TUNING_FILE_NAME)
    , mDAPTuningFileV28(DEFAULT_DAP_TUNING_V28_FILE_NAME)
    , mDAPGains(0)
    , mDAPSurDecEnable(true)
    , mHasAssociateInput(false)
    , mHasSystemInput(false)
    , mHasAppInput(false)
    , mDAPActiveDownmix(true)
    , mDAPCenterSpreadEnable(false)
    , mDAPModeler(false)
    , mDualOutputFlag(false)
    , mActivateOTTSignal(false)
    , mAtmosLock(false)//off(default) if mActivateOTTSignal is true
    , mPause(false)//Unpause(default) if mActivateOTTSignal is true
    , mMain1IsDummy(false)
    , mOTTSoundInputEnable(false)
    , mIsLegacyDDPOut(false)
    , mDolbyInputCMDMask(0)
    , mEnforceTimeslice(0)
    , mTVTuningFlag(false)
    , mFullDAPDisable(0)
    , mHdmiOutputType(0)
    , mDapOnly(0)
    , mContentProcessEnable(0)
    , mVersion(0)
    , mFlapMaxRenderOutputs(8)//Range 0...32
    , mFlexrStreamConfig(FLEXR_STREAM_CONFIG_FILE)
    , mFlexrDeviceConfig(FLEXR_DEVICE_CONFIG_FILE)
    , mPcmrEffectOut(0)
{
    ALOGD("+%s() mAudioOutFlags %d mAudioStreamOutFormat %#x mHasAssociateInput %d mHasSystemInput %d AppInput %d\n",
          __FUNCTION__, mAudioOutFlags, mAudioStreamOutFormat, mHasAssociateInput, mHasSystemInput, mHasAppInput);
    mConfigParams = PrepareConfigParams(MAX_ARGC, MAX_ARGV_STRING_LEN);
    if (!mConfigParams) {
        ALOGD("%s() line %d prepare the array fail", __FUNCTION__, __LINE__);
        return;
    }

    mRuntimeConfigParams = PrepareConfigParams(MAX_ARGC, MAX_ARGV_STRING_LEN);
    if (!mRuntimeConfigParams) {
        ALOGD("%s() line %d prepare the array fail", __FUNCTION__, __LINE__);
        return;
    }

    mCodecConfigParams = PrepareConfigParams(MAX_ARGC, MAX_ARGV_STRING_LEN);
    if (!mCodecConfigParams) {
        ALOGD("%s() line %d prepare the array fail", __FUNCTION__, __LINE__);
        return;
    }

    mEncConfigParams = PrepareConfigParams(MAX_ARGC, MAX_ARGV_STRING_LEN);
    if (!mEncConfigParams) {
        ALOGD("%s() line %d prepare the array fail", __FUNCTION__, __LINE__);
        return;
    }

    memset(mDolbyMain1FileName, 0, sizeof(mDolbyMain1FileName));
    memcpy(mDolbyMain1FileName, DEFAULT_MAIN_DDP_FILE_NAME, sizeof(DEFAULT_MAIN_DDP_FILE_NAME));
    memset(mDolbyMain2FileName, 0, sizeof(mDolbyMain2FileName));
    memcpy(mDolbyMain2FileName, DEFAULT_DUMMY_DDP_FILE_NAME, sizeof(DEFAULT_DUMMY_DDP_FILE_NAME));
    memset(mUserDapTuningFile, 0, sizeof(mUserDapTuningFile));
    memset(mUserFlexrStreamConfig, 0, sizeof(mUserFlexrStreamConfig));
    memset(mUserFlexrDeviceConfig, 0, sizeof(mUserFlexrDeviceConfig));

    char params_bin[] = "ms12_exec";
    sprintf(mConfigParams[mParamNum++], "%s", params_bin);
    sprintf(mRuntimeConfigParams[mRuntimeParamNum++], "%s", params_bin);
    sprintf(mCodecConfigParams[mCodecParamNum++], "%s", params_bin);
    sprintf(mEncConfigParams[mEncParamNum++], "%s", params_bin);

    //TODO: use a system property to override default DAP tuning file name
    // If we detected DAP tuning file exists then DAP will be enabled with both
    // content and device processing. And the speaker output will be from DAP output
    if (((access(mDAPTuningFile, F_OK)) != -1) || ((access(mDAPTuningFileV28, F_OK)) != -1)) {
        mDAPInitMode = 2;
        if ((access(mDAPTuningFileV28, F_OK) != -1) && (access(mFlexrStreamConfig, F_OK) != -1) && (access(mFlexrDeviceConfig, F_OK) != -1)) {
            mDAPInitMode = 3;
        }

    }

    ALOGD("-%s() main1 %s main2 %s DAPInitMode %d", __FUNCTION__, mDolbyMain1FileName, mDolbyMain2FileName, mDAPInitMode);
}

DolbyMS12ConfigParams::~DolbyMS12ConfigParams()
{
    ALOGD("+%s()", __FUNCTION__);
    CleanupConfigParams(mConfigParams, MAX_ARGC);
    CleanupConfigParams(mRuntimeConfigParams, MAX_ARGC);
    CleanupConfigParams(mCodecConfigParams, MAX_ARGC);
    CleanupConfigParams(mEncConfigParams, MAX_ARGC);
    ALOGD("-%s()", __FUNCTION__);
}


void DolbyMS12ConfigParams::SetAudioStreamOutParams(
    audio_output_flags_t flags
    , audio_format_t input_format
    , audio_channel_mask_t channel_mask
    , int sample_rate
    , int output_config)
{
    ALOGD("+%s()", __FUNCTION__);
    mAudioOutFlags = flags;
    mAudioStreamOutFormat = input_format;
    mDolbyMS12OutChannelMask[MS12_INPUT_MAIN] = channel_mask;
    mDolbyMS12OutConfig = output_config & MS12_OUTPUT_MASK_PUBLIC;

    // speaker output w/o a DAP tuning file will use downmix output instead
    if (mDolbyMS12OutConfig & MS12_OUTPUT_MASK_SPEAKER) {
        if (mDAPInitMode) {
            mDolbyMS12OutConfig |= MS12_OUTPUT_MASK_DAP;
        } else {
            mDolbyMS12OutConfig |= MS12_OUTPUT_MASK_STEREO;
        }
    }
    ALOGD("-%s() AudioStreamOut Flags %x Format %#x InputChannelMask %x SampleRate %d OutputConfig %#x\n",
          __FUNCTION__, mAudioOutFlags, mAudioStreamOutFormat, channel_mask,
          sample_rate, mDolbyMS12OutConfig);
}

static const ms12InputTable_t ms12InTable[] {
    {"-imddp",          MS12_INPUT_MASK_MAIN_DDP  },
    {"-impcm",          MS12_INPUT_MASK_MAIN_PCM  },
    {"-imac4",          MS12_INPUT_MASK_MAIN_AC4  },
    {"-immat",          MS12_INPUT_MASK_MAIN_MAT  },
    {"-immlp",          MS12_INPUT_MASK_MAIN_MLP  },
    {"-imheaac",        MS12_INPUT_MASK_MAIN_HEAAC},
    {"-im2",            MS12_INPUT_MASK_MAIN2     },
    {"-iui",            MS12_INPUT_MASK_UI_SOUND  },
    {"-ia",             MS12_INPUT_MASK_ASSOCIATE },
    {"-is",             MS12_INPUT_MASK_SYSTEM    },
    {"-it",             MS12_INPUT_MASK_INPUT_TYPE},

};

void DolbyMS12ConfigParams::setInputCMDMask(const char *input_cmd)
{
    int cnt = sizeof(ms12InTable)/sizeof(ms12InputTable_t);
    int num = 0;

    for (num = 0; num < cnt; num++) {
        if (strncmp(ms12InTable[num].fileTypeCmd, input_cmd, sizeof(ms12InTable[num].fileTypeCmd)) == 0) {
            mDolbyInputCMDMask = mDolbyInputCMDMask | ms12InTable[num].mask;
        }
    }
}
//input and output
int DolbyMS12ConfigParams::SetInputOutputFileName(char **ConfigParams, int *row_index)
{
    ALOGV("+%s() line %d\n", __FUNCTION__, __LINE__);
    mDolbyInputCMDMask = 0;

    if (mActivateOTTSignal == false) {
        if (mHasAssociateInput == false) {
            sprintf(ConfigParams[*row_index], "%s", "-im");
            (*row_index)++;
            if ((mAudioStreamOutFormat == AUDIO_FORMAT_AC3) || (mAudioStreamOutFormat == AUDIO_FORMAT_E_AC3)) {
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_DDP_FILE_NAME);
                (*row_index)++;
                if (mEnforceTimeslice == true) {
                    sprintf(ConfigParams[*row_index], "%s", "-enforce_timeslice");
                    (*row_index)++;
                    sprintf(ConfigParams[*row_index], "%d", mEnforceTimeslice);
                    (*row_index)++;
                }

                mMainFlags = true;
                mAppSoundFlags = false;
                mSystemSoundFlags = false;
                setInputCMDMask("-imddp");
            } else if (mAudioStreamOutFormat == AUDIO_FORMAT_MAT) {
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_MAT_FILE_NAME);
                (*row_index)++;
                mMainFlags = true;
                mAppSoundFlags = false;
                mSystemSoundFlags = false;
                setInputCMDMask("-immat");
            } else if (mAudioStreamOutFormat == AUDIO_FORMAT_DOLBY_TRUEHD) {
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_MLP_FILE_NAME);
                (*row_index)++;
                mMainFlags = true;
                mAppSoundFlags = false;
                mSystemSoundFlags = false;
                setInputCMDMask("-immlp");
            } else if (mAudioStreamOutFormat == AUDIO_FORMAT_AC4) {
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_AC4_FILE_NAME);
                (*row_index)++;
                mMainFlags = true;
                mAppSoundFlags = false;
                mSystemSoundFlags = false;
                setInputCMDMask("-imac4");
            } else if ((mAudioStreamOutFormat == AUDIO_FORMAT_AAC) ||
                (mAudioStreamOutFormat == AUDIO_FORMAT_HE_AAC_V1) ||
                (mAudioStreamOutFormat == AUDIO_FORMAT_HE_AAC_V2)) {
                //fixme, which he-aac format is allowed to this flow.
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_HEAAC_ADTS_FILE_NAME);
                (*row_index)++;
                mMainFlags = true;
                mAppSoundFlags = false;
                mSystemSoundFlags = false;
                setInputCMDMask("-imheaac");
            } else if (mAudioStreamOutFormat == AUDIO_FORMAT_AAC_LATM) {
                //fixme, which he-aac format is allowed to this flow.
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_HEAAC_LOAS_FILE_NAME);
                (*row_index)++;
                mMainFlags = true;
                mAppSoundFlags = false;
                mSystemSoundFlags = false;
                setInputCMDMask("-imheaac");
            } else { //others the format is pcm
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_PCM_FILE_NAME);
                (*row_index)++;
                mMainFlags = true;
                mAppSoundFlags = true;
                mSystemSoundFlags = true;
                setInputCMDMask("-impcm");
            }
        } else {

            if ((mAudioStreamOutFormat == AUDIO_FORMAT_AC3) || (mAudioStreamOutFormat == AUDIO_FORMAT_E_AC3)) {
                sprintf(ConfigParams[*row_index], "%s", "-im");
                setInputCMDMask("-imddp");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_DDP_FILE_NAME);
                (*row_index)++;

                sprintf(ConfigParams[*row_index], "%s", "-ia");
                setInputCMDMask("-ia");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_ASSOCIATE_DDP_FILE_NAME);
                (*row_index)++;

                mMainFlags = true;
                mAppSoundFlags = false;
                mSystemSoundFlags = false;
            } else if (mAudioStreamOutFormat == AUDIO_FORMAT_MAT) {
                sprintf(ConfigParams[*row_index], "%s", "-im");
                setInputCMDMask("-immat");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_MAT_FILE_NAME);
                (*row_index)++;

                sprintf(ConfigParams[*row_index], "%s", "-ia");
                setInputCMDMask("-ia");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_ASSOCIATE_MAT_FILE_NAME); //TODO:Need to confirm if MAT supports Associated
                (*row_index)++;

                mMainFlags = true;
                mAppSoundFlags = false;
                mSystemSoundFlags = false;
            } else if (mAudioStreamOutFormat == AUDIO_FORMAT_DOLBY_TRUEHD) {
                sprintf(ConfigParams[*row_index], "%s", "-im");
                setInputCMDMask("-immlp");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_MLP_FILE_NAME);
                (*row_index)++;
                mMainFlags = true;
                mAppSoundFlags = false;
                mSystemSoundFlags = false;
            } else if (mAudioStreamOutFormat == AUDIO_FORMAT_AC4) {
                sprintf(ConfigParams[*row_index], "%s", "-im");
                setInputCMDMask("-imac4");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_AC4_FILE_NAME);
                (*row_index)++;
                mMainFlags = true;
                mAppSoundFlags = false;
                mSystemSoundFlags = false;
            } else if ((mAudioStreamOutFormat == AUDIO_FORMAT_AAC) ||
                (mAudioStreamOutFormat == AUDIO_FORMAT_HE_AAC_V1) ||
                (mAudioStreamOutFormat == AUDIO_FORMAT_HE_AAC_V2)) {
                sprintf(ConfigParams[*row_index], "%s", "-im");
                setInputCMDMask("-imheaac");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_HEAAC_ADTS_FILE_NAME);
                (*row_index)++;

                sprintf(ConfigParams[*row_index], "%s", "-ia");
                setInputCMDMask("-ia");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_ASSOCIATE_HEAAC_ADTS_FILE_NAME);
                (*row_index)++;

                mMainFlags = true;
                mAppSoundFlags = false;
                mSystemSoundFlags = false;
            } else if (mAudioStreamOutFormat == AUDIO_FORMAT_AAC_LATM) {
                sprintf(ConfigParams[*row_index], "%s", "-im");
                setInputCMDMask("-imheaac");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_HEAAC_LOAS_FILE_NAME);
                (*row_index)++;

                sprintf(ConfigParams[*row_index], "%s", "-ia");
                setInputCMDMask("-ia");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%s", DEFAULT_ASSOCIATE_HEAAC_LOAS_FILE_NAME);
                (*row_index)++;

                mMainFlags = true;
                mAppSoundFlags = false;
                mSystemSoundFlags = false;
            }
        }
    }

    // have active OTT signal,then configure input Main program input filename? zz
    if (mActivateOTTSignal == true) {
        if ((mAudioStreamOutFormat == AUDIO_FORMAT_AC3) || (mAudioStreamOutFormat == AUDIO_FORMAT_E_AC3) || mMain1IsDummy) {
            sprintf(ConfigParams[*row_index], "%s", "-im");
            setInputCMDMask("-imddp");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", mDolbyMain1FileName);
            (*row_index)++;

            sprintf(ConfigParams[*row_index], "%s", "-im2");
            setInputCMDMask("-im2");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", mDolbyMain2FileName);
            (*row_index)++;
            ALOGD("%s() line %d main1 %s main2 %s", __FUNCTION__, __LINE__, mDolbyMain1FileName, mDolbyMain2FileName);
        } else if (mAudioStreamOutFormat == AUDIO_FORMAT_MAT) {
            sprintf(ConfigParams[*row_index], "%s", "-im");
            setInputCMDMask("-immat");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_MAT_FILE_NAME);
            (*row_index)++;

            sprintf(ConfigParams[*row_index], "%s", "-im2");
            setInputCMDMask("-im2");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", mDolbyMain2FileName);
            (*row_index)++;
            ALOGD("%s() line %d main1 %s main2 %s", __FUNCTION__, __LINE__, mDolbyMain1FileName, mDolbyMain2FileName);
        } else if (mAudioStreamOutFormat == AUDIO_FORMAT_DOLBY_TRUEHD) {
            sprintf(ConfigParams[*row_index], "%s", "-im");
            setInputCMDMask("-immlp");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_MLP_FILE_NAME);
            (*row_index)++;

            ALOGD("%s() line %d main1 %s", __FUNCTION__, __LINE__,  DEFAULT_MAIN_MLP_FILE_NAME);
        } else if (mAudioStreamOutFormat == AUDIO_FORMAT_AC4) {
            sprintf(ConfigParams[*row_index], "%s", "-im");
            setInputCMDMask("-imac4");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", DEFAULT_MAIN_AC4_FILE_NAME);
            (*row_index)++;
            ALOGD("%s() line %d main1 %s", __FUNCTION__, __LINE__, mDolbyMain1FileName);
        }
        if (mOTTSoundInputEnable == true && mAudioStreamOutFormat != AUDIO_FORMAT_AC4) {
            sprintf(ConfigParams[*row_index], "%s", "-iui");
            setInputCMDMask("-iui");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", DEFAULT_OTT_PCM_FILE_NAME);
            (*row_index)++;
        }
    }

    if (mHasSystemInput == true) {
        sprintf(ConfigParams[*row_index], "%s", "-is");
        setInputCMDMask("-is");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%s", DEFAULT_SYSTEM_PCM_FILE_NAME);
        (*row_index)++;
    }

    if (mHasAppInput == true) {
        sprintf(ConfigParams[*row_index], "%s", "-ias");
        setInputCMDMask("-ias");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%s", DEFAULT_APPLICATION_PCM_FILE_NAME);
        (*row_index)++;
    }

    if (mDolbyMS12OutConfig & MS12_OUTPUT_MASK_DD) {
        sprintf(ConfigParams[*row_index], "%s", "-od");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%s", DEFAULT_OUTPUT_DD_FILE_NAME);
        (*row_index)++;
    }

    if (mDolbyMS12OutConfig & MS12_OUTPUT_MASK_DDP) {
        sprintf(ConfigParams[*row_index], "%s", "-odp");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%s", DEFAULT_OUTPUT_DDP_FILE_NAME);
        (*row_index)++;
    }

    if (mDolbyMS12OutConfig & MS12_OUTPUT_MASK_MAT) {
        sprintf(ConfigParams[*row_index], "%s", "-omat");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%s", DEFAULT_OUTPUT_MAT_FILE_NAME);
        (*row_index)++;
    }

    if (mDolbyMS12OutConfig & MS12_OUTPUT_MASK_DAP) {
        if (mVersion == MS12_VERSION_28) {
            sprintf(ConfigParams[*row_index], "%s", "-o_flap_speaker");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", DEFAULT_OUTPUT_DAP_FILE_NAME);
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", "-flap_max_render_outputs");//flap_max_render_outputs
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mFlapMaxRenderOutputs);
            (*row_index)++;
        } else {
            sprintf(ConfigParams[*row_index], "%s", "-o_dap_speaker");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", DEFAULT_OUTPUT_DAP_FILE_NAME);
            (*row_index)++;
        }
    }

    if (mDolbyMS12OutConfig & MS12_OUTPUT_MASK_MC) {
        sprintf(ConfigParams[*row_index], "%s", "-om");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%s", DEFAULT_OUTPUT_PCM_MULTI_FILE_NAME);
        (*row_index)++;
    }

    if (mDolbyMS12OutConfig & MS12_OUTPUT_MASK_STEREO) {
        sprintf(ConfigParams[*row_index], "%s", "-oms");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%s", DEFAULT_OUTPUT_PCM_DOWNMIX_FILE_NAME);
        (*row_index)++;
    }

    ALOGV("-%s() line %d\n", __FUNCTION__, __LINE__);
    return 0;
}

int DolbyMS12ConfigParams::ChannelMask2ChannelConfig(audio_channel_mask_t channel_mask)
{
    ALOGV("+%s() line %d\n", __FUNCTION__, __LINE__);
    int ChannelConfiguration;
    switch (channel_mask & ~AUDIO_CHANNEL_OUT_LOW_FREQUENCY) {
    case AUDIO_CHANNEL_OUT_MONO: // C
        ChannelConfiguration = 1;
        break;
    case AUDIO_CHANNEL_OUT_STEREO: // L, R
        ChannelConfiguration = 2;
        break;
    case (AUDIO_CHANNEL_OUT_FRONT_LEFT | AUDIO_CHANNEL_OUT_FRONT_RIGHT | AUDIO_CHANNEL_OUT_FRONT_CENTER): // L, R, C
        ChannelConfiguration = 3;
        break;
    case (AUDIO_CHANNEL_OUT_FRONT_LEFT | AUDIO_CHANNEL_OUT_FRONT_RIGHT | AUDIO_CHANNEL_OUT_BACK_CENTER): // L, R, S
        ChannelConfiguration = 4;
        break;
    case (AUDIO_CHANNEL_OUT_FRONT_LEFT | AUDIO_CHANNEL_OUT_FRONT_RIGHT | AUDIO_CHANNEL_OUT_FRONT_CENTER | AUDIO_CHANNEL_OUT_BACK_CENTER):// L, R, C, S
        ChannelConfiguration = 5;
        break;
    case (AUDIO_CHANNEL_OUT_FRONT_LEFT | AUDIO_CHANNEL_OUT_FRONT_RIGHT | AUDIO_CHANNEL_OUT_BACK_LEFT | AUDIO_CHANNEL_OUT_BACK_RIGHT):// L, R, LS, RS
        ChannelConfiguration = 6;
        break;
    case (AUDIO_CHANNEL_OUT_FRONT_LEFT | AUDIO_CHANNEL_OUT_FRONT_RIGHT | AUDIO_CHANNEL_OUT_FRONT_CENTER | AUDIO_CHANNEL_OUT_BACK_LEFT | AUDIO_CHANNEL_OUT_BACK_RIGHT):// L, R, C, LS, RS
        ChannelConfiguration = 7;
        break;
    case (AUDIO_CHANNEL_OUT_7POINT1 & ~AUDIO_CHANNEL_OUT_LOW_FREQUENCY):
        ChannelConfiguration = 21;
        break;
    default:
        ChannelConfiguration = DEFAULT_SOUNDS_CHANNEL_CONFIGURATION;
        break;
    }

    ALOGV("-%s() line %d ChannelConfiguration %d\n", __FUNCTION__, __LINE__, ChannelConfiguration);
    return ChannelConfiguration;
}

int DolbyMS12ConfigParams::ChannelMask2LFEConfig(audio_channel_mask_t channel_mask)
{
    return (channel_mask & AUDIO_CHANNEL_OUT_LOW_FREQUENCY) ? 1 : 0;
}

int aml_getprop_int(const char *path)
{
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = 0;
    int value = 0;

    ret = property_get(path, buf, NULL);
    if (ret > 0) {
        sscanf(buf, "%d", &value);
    }

    return value;
}

//functional switches
int DolbyMS12ConfigParams::SetFunctionalSwitches(char **ConfigParams, int *row_index)
{
    ALOGV("+%s() line %d\n", __FUNCTION__, __LINE__);

    if ((mAudioStreamOutFormat == AUDIO_FORMAT_MAT) && (mDolbyMS12OutConfig & MS12_OUTPUT_MASK_SPEAKER)) {
        if (mTVTuningFlag) {
            sprintf(ConfigParams[*row_index], "%s", "-tv_tuning");
            (*row_index)++;
        }

    }

    if (mDolbyMS12OutConfig & MS12_OUTPUT_MASK_STEREO) {
        if ((mDRCBoostStereo >= 0) && (mDRCBoostStereo <= 100)) {
            if (mVersion == MS12_VERSION_28) {
                sprintf(ConfigParams[*row_index], "%s", "-drc_boost_stereo");
            } else {
                sprintf(ConfigParams[*row_index], "%s", "-bs");
            }
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mDRCBoostStereo);
            (*row_index)++;
        }

        if ((mDRCCutStereo >= 0) && (mDRCCutStereo <= 100)) {
            if (mVersion == MS12_VERSION_28) {
                sprintf(ConfigParams[*row_index], "%s", "-drc_cut_stereo");
            } else {
                sprintf(ConfigParams[*row_index], "%s", "-cs");
            }
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mDRCCutStereo);
            (*row_index)++;
        }
    }

    if (mDolbyMS12OutConfig & MS12_OUTPUT_MASK_MC && mVersion == MS12_VERSION_28) {
        if ((mDRCBoostStereo >= 0) && (mDRCBoostStereo <= 100)) {
            sprintf(ConfigParams[*row_index], "%s", "-drc_boost_multichannel");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mDRCBoostStereo);
            (*row_index)++;
        }

        if ((mDRCCutStereo >= 0) && (mDRCCutStereo <= 100)) {
            sprintf(ConfigParams[*row_index], "%s", "-drc_cut_multichannel");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mDRCCutStereo);
            (*row_index)++;
        }
        sprintf(ConfigParams[*row_index], "%s", "-drc_multichannel");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDRCModesOfDownmixedOutput);
        (*row_index)++;
    }

    // //fixme, not use this params
    // if (mMultiOutputFlag == true) {
    //     sprintf(ConfigParams[*row_index], "%s", "-mc");
    //     (*row_index)++;
    //     sprintf(ConfigParams[*row_index], "%d", 1);
    //     (*row_index)++;
    // }
    if (mVersion == MS12_VERSION_28) {
        if (mDolbyMS12OutConfig & MS12_OUTPUT_MASK_DAP) {
            if ((mDRCBoostStereo >= 0) && (mDRCBoostStereo <= 100)) {
                sprintf(ConfigParams[*row_index], "%s", "-drc_boost_flap");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%d", mDRCBoostStereo);
                (*row_index)++;
            }

            if ((mDRCCutStereo >= 0) && (mDRCCutStereo <= 100)) {
                sprintf(ConfigParams[*row_index], "%s", "-drc_cut_flap");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%d", mDRCCutStereo);
                (*row_index)++;
            }
        }
    } else  {
        if ((mDRCBoost >= 0) && (mDRCBoost <= 100)) {
            sprintf(ConfigParams[*row_index], "%s", "-b");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mDRCBoost);
            (*row_index)++;
        }

        if ((mDRCCut >= 0) && (mDRCCut <= 100)) {
            sprintf(ConfigParams[*row_index], "%s", "-c");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mDRCCut);
            (*row_index)++;
        }
    }

    if (mPcmrEffectOut) {
        sprintf(ConfigParams[*row_index], "%s", "-pcmr_effect_out");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mPcmrEffectOut);
        (*row_index)++;
    }

    if (mAppSoundFlags == true) {
        sprintf(ConfigParams[*row_index], "%s", "-chas");
        (*row_index)++;
        if (mVersion == MS12_VERSION_28) {
            switch (ChannelMask2ChannelConfig(mDolbyMS12OutChannelMask[MS12_INPUT_APP])) {
            case 1:
                sprintf(ConfigParams[*row_index], "%s", "MONO");
                break;
            case 2:
                sprintf(ConfigParams[*row_index], "%s", "STEREO");
                break;
            case 7:
                sprintf(ConfigParams[*row_index], "%s", "5.1");
                break;
            default:
                sprintf(ConfigParams[*row_index], "%s", "STEREO");
                break;
            }
            (*row_index)++;
        } else {
            sprintf(ConfigParams[*row_index], "%d", ChannelMask2ChannelConfig(mDolbyMS12OutChannelMask[MS12_INPUT_APP]));
            (*row_index)++;
        }
    }

    // Channel configuration of OTT Sounds input
    if ((mActivateOTTSignal == true) && (mMain1IsDummy == true) && (mOTTSoundInputEnable == true)) {
        sprintf(ConfigParams[*row_index], "%s", "-chui");
        (*row_index)++;
        if (mVersion == MS12_VERSION_28) {
            switch (ChannelMask2ChannelConfig(mDolbyMS12OutChannelMask[MS12_INPUT_UI])) {
            case 1:
                sprintf(ConfigParams[*row_index], "%s", "MONO");
                break;
            case 2:
                sprintf(ConfigParams[*row_index], "%s", "STEREO");
                break;
            case 7:
                sprintf(ConfigParams[*row_index], "%s", "5.1");
                break;
            default:
                sprintf(ConfigParams[*row_index], "%s", "STEREO");
                break;
            }
            (*row_index)++;
        } else {
            sprintf(ConfigParams[*row_index], "%d", ChannelMask2ChannelConfig(mDolbyMS12OutChannelMask[MS12_INPUT_UI]));
            (*row_index)++;
        }
    }

    // use mHasSystemInput to replace mSystemSoundFlags instead //zz
    if (mHasSystemInput == true) {
        sprintf(ConfigParams[*row_index], "%s", "-chs");
        (*row_index)++;
        if (mVersion == MS12_VERSION_28) {
            switch (ChannelMask2ChannelConfig(mDolbyMS12OutChannelMask[MS12_INPUT_SYSTEM])) {
            case 1:
                sprintf(ConfigParams[*row_index], "%s", "MONO");
                break;
            case 2:
                sprintf(ConfigParams[*row_index], "%s", "STEREO");
                break;
            case 7:
                sprintf(ConfigParams[*row_index], "%s", "5.1");
                break;
            default:
                sprintf(ConfigParams[*row_index], "%s", "STEREO");
                break;
            }
            (*row_index)++;
        } else {
            sprintf(ConfigParams[*row_index], "%d", ChannelMask2ChannelConfig(mDolbyMS12OutChannelMask[MS12_INPUT_SYSTEM]));
            (*row_index)++;
        }
    }

    if (mVersion == MS12_VERSION_28) {
        if (mDAPInitMode == 2) {
            sprintf(ConfigParams[*row_index], "%s", "-flap_mode");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", 0);
            (*row_index)++;
        } else if (mDAPInitMode == 3) {
            sprintf(ConfigParams[*row_index], "%s", "-flap_mode");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", 1);
            (*row_index)++;
        }
    } else {
        if ((mDAPInitMode > 0) && (mDAPInitMode <=  2)) {
            sprintf(ConfigParams[*row_index], "%s", "-dap_init_mode");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mDAPInitMode);
            (*row_index)++;
        }

        if (mDAPVirtualBassEnable == 1) {
            sprintf(ConfigParams[*row_index], "%s", "-b_dap_vb_enable");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mDAPVirtualBassEnable);
            (*row_index)++;
        }
    }
    mDBGOut = aml_getprop_hex_int("vendor.media.audio.ms12.dbgout");
#if 0
    -dbgout             <int>   Bitmask to activate different debug wave output files (default: none)
                                0x0001: Main decoder output
                                0x0002: Associated decoder output
                                0x0004: AD mixer output
                                0x0008: Resampler output
                                0x0010: DAP Content Processing output
                                0x0020: System Sound Mixer output
                                0x0040: DAP Device Processing input
                                0x0080: OAR output
                                0x0100: PCM Renderer raw PCM output
#endif
    if (mDBGOut) {
        sprintf(ConfigParams[*row_index], "%s", "-dbgout");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDBGOut);
        (*row_index)++;
    }
    if (mVersion == MS12_VERSION_28) {
        sprintf(ConfigParams[*row_index], "%s", "-drc_stereo");
    } else {
        sprintf(ConfigParams[*row_index], "%s", "-drc");
    }
    (*row_index)++;
    sprintf(ConfigParams[*row_index], "%d", mDRCModesOfDownmixedOutput);
    (*row_index)++;

    if (mDAPDRCMode == 1) {
        if (mVersion == MS12_VERSION_28) {
            sprintf(ConfigParams[*row_index], "%s", "-drc_flap");
        } else {
            sprintf(ConfigParams[*row_index], "%s", "-dap_drc");
        }
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDAPDRCMode);
        (*row_index)++;
    }

    {
        sprintf(ConfigParams[*row_index], "%s", "-dmx");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDownmixMode);
        (*row_index)++;
    }

    if (mEvaluationMode == 1) {
        sprintf(ConfigParams[*row_index], "%s", "-eval");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mEvaluationMode);
        (*row_index)++;
    }

    if (mVersion != MS12_VERSION_28) {
        {
            sprintf(ConfigParams[*row_index], "%s", "-las");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", ChannelMask2LFEConfig(mDolbyMS12OutChannelMask[MS12_INPUT_APP]));
            (*row_index)++;
        }

        {
            sprintf(ConfigParams[*row_index], "%s", "-ls");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", ChannelMask2LFEConfig(mDolbyMS12OutChannelMask[MS12_INPUT_SYSTEM]));
            (*row_index)++;
        }

        // LFE present in OTT Sounds input
        if ((mActivateOTTSignal == true) && (mMain1IsDummy == true) && (mOTTSoundInputEnable == true)) {
            sprintf(ConfigParams[*row_index], "%s", "-lui");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", ChannelMask2LFEConfig(mDolbyMS12OutChannelMask[MS12_INPUT_UI]));
            (*row_index)++;
        }
    }
    //TODO: when ms12 HDMI mode is set to FULL or eARC, the downstream sink
    // supports Dolby MAT and if the output mode is set to DD+ output then
    // legacy_ddplus_out will be set to 1 as default value. Atmos in DD+ Joc
    // will be disabled, unless another legacy_ddplus_out=0 is set explicitly.
    // Need provide an API to allow audio HAL to specify whether legacy output
    // is needed from DDP output.

    if (mDolbyMS12OutConfig & (MS12_OUTPUT_MASK_DD|MS12_OUTPUT_MASK_DDP)) {
        sprintf(ConfigParams[*row_index], "%s", "-legacy_ddplus_out");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mIsLegacyDDPOut);
        (*row_index)++;
    }

    if (mHdmiOutputType) {
        sprintf(ConfigParams[*row_index], "%s", "-hdmi_output_type");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mHdmiOutputType);
        (*row_index)++;
    }

    if (mDonwnmix71PCMto51 == 1) {
        sprintf(ConfigParams[*row_index], "%s", "-mc_5_1_dmx");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDonwnmix71PCMto51);
        (*row_index)++;
    }

    if (1/*mLockingChannelModeENC == 1*/) {
        sprintf(ConfigParams[*row_index], "%s", "-chmod_locking");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mLockingChannelModeENC);
        (*row_index)++;
    }

    if (mRISCPrecisionFlag == 0) {
        sprintf(ConfigParams[*row_index], "%s", "-p");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mRISCPrecisionFlag);
        (*row_index)++;
    }

    if (mDualMonoReproMode != 0) {
        sprintf(ConfigParams[*row_index], "%s", "-u");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDualMonoReproMode);
        (*row_index)++;
    }

    if ((mVerbosity >= 0) && (mVerbosity <= 3)) {
        sprintf(ConfigParams[*row_index], "%s", "-v");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mVerbosity);
        (*row_index)++;
    }

    if ((mOutputBitDepth == 16) || (mOutputBitDepth == 24) || (mOutputBitDepth == 32)) {
        sprintf(ConfigParams[*row_index], "%s", "-w");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mOutputBitDepth);
        (*row_index)++;
    }

    if ((mOutputBitDepth2 == 16) || (mOutputBitDepth2 == 24) || (mOutputBitDepth2 == 32)) {
        sprintf(ConfigParams[*row_index], "%s", "-w2");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mOutputBitDepth2);
        (*row_index)++;
    }

    if (isAssociatedAudioControlSuitable()) {
        sprintf(ConfigParams[*row_index], "%s", "-xa");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mAssociatedAudioMixing);
        (*row_index)++;
    }

    //if (mSystemAPPAudioMixing == 0)
    {
        sprintf(ConfigParams[*row_index], "%s", "-xs");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mSystemAPPAudioMixing);
        (*row_index)++;
    }

    if (isAssociatedAudioControlSuitable()) { //set this params when dual input.
        if (mUserControlVal > 32) {
            mUserControlVal = 32;
        } else if (mUserControlVal < -32) {
            mUserControlVal = -32;
        }
        sprintf(ConfigParams[*row_index], "%s", "-xu");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mUserControlVal);
        (*row_index)++;
    }


    //fixme, which params are suitable
    if (mMainFlags == true) {
        sprintf(ConfigParams[*row_index], "%s", "-main1_mixgain");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d", mMain1MixGain.target, mMain1MixGain.duration, mMain1MixGain.shape);//choose mid-val
        (*row_index)++;
    }

    if (mHasAssociateInput == true) {
        sprintf(ConfigParams[*row_index], "%s", "-main2_mixgain");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d", mMain2MixGain.target, mMain2MixGain.duration, mMain2MixGain.shape);//choose mid-val
        (*row_index)++;
    }

    if ((mActivateOTTSignal == true) && (mMain1IsDummy == true) && (mOTTSoundInputEnable == true)) {
        sprintf(ConfigParams[*row_index], "%s", "-ui_mixgain");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d", mOTTMixGain.target, mOTTMixGain.duration, mOTTMixGain.shape);
        (*row_index)++;
    }

    if ((mMainFlags == true) && (mHasSystemInput == true)) {
        sprintf(ConfigParams[*row_index], "%s", "-sys_prim_mixgain");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d", mSysPrimMixGain.target, mSysPrimMixGain.duration, mSysPrimMixGain.shape);//choose mid-val
        (*row_index)++;
    }

    if (mAppSoundFlags == true) {
        sprintf(ConfigParams[*row_index], "%s", "-sys_apps_mixgain");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d", mSysAppsMixGain.target, mSysAppsMixGain.duration, mSysAppsMixGain.shape);//choose mid-val
        (*row_index)++;
    }

    if (mHasSystemInput == true) {
        sprintf(ConfigParams[*row_index], "%s", "-sys_syss_mixgain");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d", mSysSyssMixGain.target, mSysSyssMixGain.duration, mSysSyssMixGain.shape);//choose mid-val
        (*row_index)++;
    }

    if (mDapOnly == 1) {
        sprintf(ConfigParams[*row_index], "%s", "-dap_only");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDapOnly);
        (*row_index)++;
    }

    if (mContentProcessEnable) {
        sprintf(ConfigParams[*row_index], "%s", "-hal_content_process");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mContentProcessEnable);
        (*row_index)++;
    }

    ALOGV("-%s() line %d\n", __FUNCTION__, __LINE__);
    return 0;
}

#if 0
//functional switches
int DolbyMS12ConfigParams::SetFunctionalSwitchesRuntime(char **ConfigParams, int *row_index)
{
    ALOGV("+%s() line %d\n", __FUNCTION__, __LINE__);

    if (mDualMonoReproMode != 0) {
        sprintf(ConfigParams[*row_index], "%s", "-u");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDualMonoReproMode);
        (*row_index)++;
    }

    if (mDRCBoostStereo != 100) {
        sprintf(ConfigParams[*row_index], "%s", "-bs");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDRCBoostStereo);
        (*row_index)++;
    }

    if (mDRCCutStereo != 100) {
        sprintf(ConfigParams[*row_index], "%s", "-cs");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDRCCutStereo);
        (*row_index)++;
    }

    if (mDRCBoostStereo != 100) {
        sprintf(ConfigParams[*row_index], "%s", "-b");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDRCBoost);
        (*row_index)++;
    }

    if (mDRCCut != 100) {
        sprintf(ConfigParams[*row_index], "%s", "-c");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDRCCut);
        (*row_index)++;
    }

    if (mAppSoundFlags == true) {
        sprintf(ConfigParams[*row_index], "%s", "-chas");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mChannelConfAppSoundsIn);
        (*row_index)++;
    }

    if ((mActivateOTTSignal == true) && (mMain1IsDummy == true) && (mOTTSoundInputEnable == true)) {
        sprintf(ConfigParams[*row_index], "%s", "-chui");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mChannelConfOTTSoundsIn);
        (*row_index)++;
    }

    if (mHasSystemInput == true) {
        sprintf(ConfigParams[*row_index], "%s", "-chs");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mChannelConfSystemIn);
        (*row_index)++;
    }

    {
        sprintf(ConfigParams[*row_index], "%s", "-drc");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDRCModesOfDownmixedOutput);
        (*row_index)++;
    }

    if (mDAPDRCMode == 1) {
        sprintf(ConfigParams[*row_index], "%s", "-dap_drc");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDAPDRCMode);
        (*row_index)++;
    }

    if (mDownmixMode == 1) {
        sprintf(ConfigParams[*row_index], "%s", "-dmx");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDownmixMode);
        (*row_index)++;
    }

    if (mLFEPresentInAppSoundIn == 0) {
        sprintf(ConfigParams[*row_index], "%s", "-las");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mLFEPresentInAppSoundIn);
        (*row_index)++;
    }

    if (mLFEPresentInSystemSoundIn == 1) {
        sprintf(ConfigParams[*row_index], "%s", "-ls");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mLFEPresentInSystemSoundIn);
        (*row_index)++;
    }

    if ((mActivateOTTSignal == true) && (mMain1IsDummy == true) && (mOTTSoundInputEnable == true)) {
        sprintf(ConfigParams[*row_index], "%s", "-lui");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mLFEPresentInOTTSoundIn);
        (*row_index)++;
    }

    if ((mAssociatedAudioMixing == 0) && (mHasAssociateInput == true)) {
        sprintf(ConfigParams[*row_index], "%s", "-xa");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mAssociatedAudioMixing);
        (*row_index)++;
    }

    //if (mSystemAPPAudioMixing == 0)
    {
        sprintf(ConfigParams[*row_index], "%s", "-xs");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mSystemAPPAudioMixing);
        (*row_index)++;
    }

    if (mHasAssociateInput == true) { //set this params when dual input.
        if (mUserControlVal > 32) {
            mUserControlVal = 32;
        } else if (mUserControlVal < -32) {
            mUserControlVal = -32;
        }
        sprintf(ConfigParams[*row_index], "%s", "-xu");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mUserControlVal);
        (*row_index)++;
    }


    //fixme, which params are suitable
    if (mMainFlags == true) {
        sprintf(ConfigParams[*row_index], "%s", "-main1_mixgain");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d", mMain1MixGain.target, mMain1MixGain.duration, mMain1MixGain.shape);//choose mid-val
        (*row_index)++;
    }

    if (mHasAssociateInput == true) {
        sprintf(ConfigParams[*row_index], "%s", "-main2_mixgain");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d", mMain2MixGain.target, mMain2MixGain.duration, mMain2MixGain.shape);//choose mid-val
        (*row_index)++;
    }

    if ((mActivateOTTSignal == true) && (mMain1IsDummy == true) && (mOTTSoundInputEnable == true)) {
        sprintf(ConfigParams[*row_index], "%s", "-ui_mixgain");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d", mOTTMixGain.target, mOTTMixGain.duration, mOTTMixGain.shape);
        (*row_index)++;
    }

    if ((mMainFlags == true) && (mHasSystemInput == true)) {
        sprintf(ConfigParams[*row_index], "%s", "-sys_prim_mixgain");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d", mSysPrimMixGain.target, mSysPrimMixGain.duration, mSysPrimMixGain.shape);//choose mid-val
        (*row_index)++;
    }

    if (mAppSoundFlags == true) {
        sprintf(ConfigParams[*row_index], "%s", "-sys_apps_mixgain");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d", mSysAppsMixGain.target, mSysAppsMixGain.duration, mSysAppsMixGain.shape);//choose mid-val
        (*row_index)++;
    }

    if (mHasSystemInput == true) {
        sprintf(ConfigParams[*row_index], "%s", "-sys_syss_mixgain");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d", mSysSyssMixGain.target, mSysSyssMixGain.duration, mSysSyssMixGain.shape);//choose mid-val
        (*row_index)++;
    }

    ALOGV("-%s() line %d\n", __FUNCTION__, __LINE__);
    return 0;
}

int DolbyMS12ConfigParams::SetFunctionalSwitchesRuntime_lite(char **ConfigParams, int *row_index)
{
    ALOGV("+%s() line %d\n", __FUNCTION__, __LINE__);

    sprintf(ConfigParams[*row_index], "%s", "-main1_mixgain");
    (*row_index)++;
    sprintf(ConfigParams[*row_index], "%d,%d,%d", mMain1MixGain.target, mMain1MixGain.duration, mMain1MixGain.shape);//choose mid-val
    (*row_index)++;

    sprintf(ConfigParams[*row_index], "%s", "-main2_mixgain");
    (*row_index)++;
    sprintf(ConfigParams[*row_index], "%d,%d,%d", mMain2MixGain.target, mMain2MixGain.duration, mMain2MixGain.shape);//choose mid-val
    (*row_index)++;

    sprintf(ConfigParams[*row_index], "%s", "-ui_mixgain");
    (*row_index)++;
    sprintf(ConfigParams[*row_index], "%d,%d,%d", mOTTMixGain.target, mOTTMixGain.duration, mOTTMixGain.shape);
    (*row_index)++;

    sprintf(ConfigParams[*row_index], "%s", "-sys_prim_mixgain");
    (*row_index)++;
    sprintf(ConfigParams[*row_index], "%d,%d,%d", mSysPrimMixGain.target, mSysPrimMixGain.duration, mSysPrimMixGain.shape);//choose mid-val
    (*row_index)++;

    sprintf(ConfigParams[*row_index], "%s", "-sys_apps_mixgain");
    (*row_index)++;
    sprintf(ConfigParams[*row_index], "%d,%d,%d", mSysAppsMixGain.target, mSysAppsMixGain.duration, mSysAppsMixGain.shape);//choose mid-val
    (*row_index)++;

    sprintf(ConfigParams[*row_index], "%s", "-sys_syss_mixgain");
    (*row_index)++;
    sprintf(ConfigParams[*row_index], "%d,%d,%d", mSysSyssMixGain.target, mSysSyssMixGain.duration, mSysSyssMixGain.shape);//choose mid-val
    (*row_index)++;

    ALOGV("-%s() line %d\n", __FUNCTION__, __LINE__);
    return 0;
}
#endif

//ddplus switches

//PCM switches
int DolbyMS12ConfigParams::SetPCMSwitches(char **ConfigParams, int *row_index)
{
    if ((mAudioStreamOutFormat & AUDIO_FORMAT_MAIN_MASK) == AUDIO_FORMAT_PCM) {
         if (mVersion == MS12_VERSION_28) {
            sprintf(ConfigParams[*row_index], "%s", "-chp");
            (*row_index)++;
            switch (ChannelMask2ChannelConfig(mDolbyMS12OutChannelMask[MS12_INPUT_MAIN])) {
            case 1:
                sprintf(ConfigParams[*row_index], "%s", "MONO");
                break;
            case 2:
                sprintf(ConfigParams[*row_index], "%s", "STEREO");
                break;
            case 7:
                sprintf(ConfigParams[*row_index], "%s", "5.1");
                break;
            default:
                sprintf(ConfigParams[*row_index], "%s", "STEREO");
                break;
            }
            (*row_index)++;
        } else {
            {
                sprintf(ConfigParams[*row_index], "%s", "-chp");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%d", ChannelMask2ChannelConfig(mDolbyMS12OutChannelMask[MS12_INPUT_MAIN]));
                (*row_index)++;
            }

            {
                sprintf(ConfigParams[*row_index], "%s", "-lp");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%d", ChannelMask2LFEConfig(mDolbyMS12OutChannelMask[MS12_INPUT_MAIN]));
                (*row_index)++;
            }
        }
        if (mActivateOTTSignal == false) {
            if ((mCompressorProfile >= 0) && (mCompressorProfile <= 5)) {
                sprintf(ConfigParams[*row_index], "%s", "-rp");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%d", mCompressorProfile);
                (*row_index)++;
            }
        }
    }

    ALOGV("-%s() line %d\n", __FUNCTION__, __LINE__);
    return 0;
}

//PCM switches
#if 0
int DolbyMS12ConfigParams::SetPCMSwitchesRuntime(char **ConfigParams, int *row_index)
{
    ALOGV("+%s() line %d\n", __FUNCTION__, __LINE__);
    if ((mSystemSoundFlags == true) || (mAppSoundFlags == true)) {
        mChannelConfigInExtPCMInput = APPSoundChannelMaskConvertToChannelConfiguration(mDolbyMS12OutChannelMask);
        {
            sprintf(ConfigParams[*row_index], "%s", "-chp");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mChannelConfigInExtPCMInput);
            (*row_index)++;
        }

        if ((mChannelConfigInExtPCMInput == 1) || (mChannelConfigInExtPCMInput == 2)) {
            mLFEPresentInExtPCMInput = false;
            sprintf(ConfigParams[*row_index], "%s", "-lp");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", 0);
            (*row_index)++;
        }
    }

    ALOGV("-%s() line %d\n", __FUNCTION__, __LINE__);
    return 0;
}
#endif

//AC4 switches
int DolbyMS12ConfigParams::SetAc4Switches(char **ConfigParams, int *row_index)
{
    ALOGV("+%s() line %d\n", __FUNCTION__, __LINE__);

    if (mAudioStreamOutFormat != AUDIO_FORMAT_AC4)
        return 0;

    if (mAC4Lang[0]) {
        sprintf(ConfigParams[*row_index], "%s", "-lang");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%s", mAC4Lang);
        (*row_index)++;
    }

    if (mAC4Lang2[0]) {
        sprintf(ConfigParams[*row_index], "%s", "-lang2");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%s", mAC4Lang2);
        (*row_index)++;
    }

    if ((mAC4Ac >= 1) && (mAC4Ac <= 3)) {
        sprintf(ConfigParams[*row_index], "%s", "-at");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mAC4Ac);
        (*row_index)++;
    }

    if ((mAC4Pat >= 0) && (mAC4Pat <= 1)) {
        sprintf(ConfigParams[*row_index], "%s", "-pat");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mAC4Pat);
        (*row_index)++;
    }

    if ((mAC4PresGroupIdx >= -1) && (mAC4PresGroupIdx <= 510)) {
        sprintf(ConfigParams[*row_index], "%s", "-ac4_pres_group_idx");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mAC4PresGroupIdx);
        (*row_index)++;
    }

    if ((mAC4De >= 0) && (mAC4De <= 12)) {
        if (mVersion == MS12_VERSION_28) {
            sprintf(ConfigParams[*row_index], "%s", "-ac4_voice_boost");
        } else {
            sprintf(ConfigParams[*row_index], "%s", "-ac4_de");
        }
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mAC4De);
        (*row_index)++;
    }

    if (mAC4ShortProgId != -1) {
        sprintf(ConfigParams[*row_index], "%s", "-ac4_short_prog_id");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mAC4ShortProgId);
        (*row_index)++;
    }

    ALOGV("-%s() line %d\n", __FUNCTION__, __LINE__);
    return 0;
}

//HE-AAC switches, all none-run-time
int DolbyMS12ConfigParams::SetHEAACSwitches(char **ConfigParams, int *row_index)
{
    ALOGV("+%s() line %d\n", __FUNCTION__, __LINE__);
    if ((mAudioStreamOutFormat == AUDIO_FORMAT_AAC) || \
                                         (mAudioStreamOutFormat == AUDIO_FORMAT_AAC_LATM) || \
                                         (mAudioStreamOutFormat == AUDIO_FORMAT_HE_AAC_V1) || \
                                         (mAudioStreamOutFormat == AUDIO_FORMAT_HE_AAC_V2)) {
        if (mHasAssociateInput == true) {
            sprintf(ConfigParams[*row_index], "%s", "-as");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mAssocInstance);
            (*row_index)++;
        }

        if ((mDefDialnormVal >= 0) && (mDefDialnormVal <= 127)) {
            sprintf(ConfigParams[*row_index], "%s", "-dn");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mDefDialnormVal);
            (*row_index)++;
        }

        if ((mDualMonoreproductionMode >= 1) && (mDualMonoreproductionMode <= 2)) {
            sprintf(ConfigParams[*row_index], "%s", "-u");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mDualMonoreproductionMode);
            (*row_index)++;
        }

        if (mAribChannelMappingFlag == 1) {
            sprintf(ConfigParams[*row_index], "%s", "-arib");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mAribChannelMappingFlag);
            (*row_index)++;
        }
    }

    ALOGV("-%s() line %d\n", __FUNCTION__, __LINE__);
    return 0;
}


//OTT PROCESSING GRAPH SWITCHES
int DolbyMS12ConfigParams::SetOTTProcessingGraphSwitches(char **ConfigParams, int *row_index)
{
    ALOGV("+%s() line %d\n", __FUNCTION__, __LINE__);
    {
        //TODO: already exist in other setting, remove here , otherwise will cause error when initializing MS12 zz
        //sprintf(ConfigParams[*row_index], "%s", "-chmod_locking");
        //(*row_index)++;
        //sprintf(ConfigParams[*row_index], "%d", mLockingChannelModeENC);
        //(*row_index)++;
    }

    if (mActivateOTTSignal == true) {
        sprintf(ConfigParams[*row_index], "%s", "-ott");
        (*row_index)++;

        // no matter mAtmosLock == true or mAtmosLock == false
        // we all need to set -atmos_locking flag
        // otherwise atmos_locking function can not perform correctly.
        //if (mAtmosLock == true)
#if 0
        {
            // MS1.3.2 use "atmos_locking" instead of "atmos_lock"
            // if we use "atmos_lock" we will get following error log from ms12:
            // "ERROR: Encoder Atmos locking parameter invalid (-atmos_locking: 0 <auto> or 1 <5.1.2 Atmos>)"
            //sprintf(ConfigParams[*row_index], "%s", "-atmos_lock");
            sprintf(ConfigParams[*row_index], "%s", "-atmos_locking");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mAtmosLock);
            (*row_index)++;
        }
#else
        {
            sprintf(ConfigParams[*row_index], "%s", "-atmos_lock");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mAtmosLock);
            (*row_index)++;
        }
#endif
    }

    ALOGV("-%s() line %d\n", __FUNCTION__, __LINE__);
    return 0;
}

//OTT PROCESSING GRAPH SWITCHES(runtime)
int DolbyMS12ConfigParams::SetOTTProcessingGraphSwitchesRuntime(char **ConfigParams, int *row_index)
{
    ALOGV("+%s() line %d\n", __FUNCTION__, __LINE__);
    if (mActivateOTTSignal == true) {

        // no matter mAtmosLock == true or mAtmosLock == false
        // we all need to set -atmos_locking flag
        // otherwise atmos_locking function can not perform correctly.
        //if (mAtmosLock == true)
#if 0
        {
            // MS1.3.2 use "atmos_locking" instead of "atmos_lock"
            // if we use "atmos_lock" we will get following error log from ms12:
            // "ERROR: Encoder Atmos locking parameter invalid (-atmos_locking: 0 <auto> or 1 <5.1.2 Atmos>)"
            //sprintf(ConfigParams[*row_index], "%s", "-atmos_lock");
            sprintf(ConfigParams[*row_index], "%s", "-atmos_locking");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mAtmosLock);
            (*row_index)++;
        }
#else
        {
            sprintf(ConfigParams[*row_index], "%s", "-atmos_lock");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mAtmosLock);
            (*row_index)++;
        }
#endif

        if ((mPause == true) || (mPause == false)) {
            sprintf(ConfigParams[*row_index], "%s", "-pause");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d", mPause);
            (*row_index)++;
        }
    }

    ALOGV("-%s() line %d\n", __FUNCTION__, __LINE__);
    return 0;
}

//DAP SWITCHES (device specific)
//all run-time
int DolbyMS12ConfigParams::SetDAPDeviceSwitches(char **ConfigParams, int *row_index, int is_runtime)
{
    String8 tmpParam("");
    ALOGV("+%s() line %d\n", __FUNCTION__, __LINE__);
    if (mDAPInitMode == 2) {
        if ((access(mUserDapTuningFile, F_OK)) == 0) {
            ALOGI("%s line %d dap path = %s\n", __FUNCTION__, __LINE__, mUserDapTuningFile);
            sprintf(ConfigParams[*row_index], "%s", "-dap_tuning");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", mUserDapTuningFile);
            (*row_index)++;
        } else {
            if (mDAPTuningFile && !is_runtime) {
                sprintf(ConfigParams[*row_index], "%s", "-dap_tuning");
                (*row_index)++;
                if (mVersion == MS12_VERSION_28) {
                    sprintf(ConfigParams[*row_index], "%s", mDAPTuningFileV28);
                } else {
                    sprintf(ConfigParams[*row_index], "%s", mDAPTuningFile);
                }
                (*row_index)++;
            }
        }
    }
    else if (mDAPInitMode == 3) {
        if ((access(mUserFlexrStreamConfig, F_OK)) == 0 && (access(mUserFlexrDeviceConfig, F_OK)) == 0) {
            ALOGI("%s line %d flexr stream config path = %s flexr device config path = %s\n", __FUNCTION__, __LINE__, mUserFlexrStreamConfig, mUserFlexrDeviceConfig);
            sprintf(ConfigParams[*row_index], "%s", "-sconf");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", mUserFlexrStreamConfig);
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", "-dconf");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%s", mUserFlexrDeviceConfig);
            (*row_index)++;
        } else {
            if ((access(mFlexrStreamConfig, F_OK) != -1) && (access(mFlexrDeviceConfig, F_OK) != -1) && !is_runtime) {
                sprintf(ConfigParams[*row_index], "%s", "-sconf");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%s", mFlexrStreamConfig);
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%s", "-dconf");
                (*row_index)++;
                sprintf(ConfigParams[*row_index], "%s", mFlexrDeviceConfig);
                (*row_index)++;
            }
        }
    }

    if ((mDAPGains >= -2080) && (mDAPGains <= 480)) {
        sprintf(ConfigParams[*row_index], "%s", "-dap_gains");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDAPGains);
        (*row_index)++;
    }

    if (mDAPSurDecEnable == false) {
        sprintf(ConfigParams[*row_index], "%s", "-dap_surround_decoder_enable");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDAPSurDecEnable);
        (*row_index)++;
    }
    /*virtualizer_mode: 0:OFF  1:ON  2:AUTO*/
    if (DeviceDAPSurroundVirtualizer.virtualizer_enable <= 2) {
        sprintf(ConfigParams[*row_index], "%s", "-dap_surround_virtualizer");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d", DeviceDAPSurroundVirtualizer.virtualizer_enable,
                DeviceDAPSurroundVirtualizer.surround_boost);
        (*row_index)++;
    }

    if (DeviceDAPGraphicEQ.eq_enable == 1) {
        sprintf(ConfigParams[*row_index], "%s", "-dap_graphic_eq");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d", DeviceDAPGraphicEQ.eq_enable, DeviceDAPGraphicEQ.eq_nb_bands);
        tmpParam += String8::format("%s", ConfigParams[*row_index]);
        int i = 0;
        for (i = 0; i < DeviceDAPGraphicEQ.eq_nb_bands; i++) {
            sprintf(ConfigParams[*row_index], ",%d", DeviceDAPGraphicEQ.eq_band_center[i]);
            tmpParam += String8::format("%s", ConfigParams[*row_index]);
        }

        for (i = 0; i < DeviceDAPGraphicEQ.eq_nb_bands; i++) {
            sprintf(ConfigParams[*row_index], ",%d", DeviceDAPGraphicEQ.eq_band_target[i]);
            tmpParam += String8::format("%s", ConfigParams[*row_index]);
        }
        memcpy(ConfigParams[*row_index], tmpParam.c_str(), strlen(tmpParam.c_str()));
        (*row_index)++;
    }
    tmpParam.clear();

    if (DeviceDAPBassEnhancer.bass_enable == 1) {
        sprintf(ConfigParams[*row_index], "%s", "-dap_bass_enhancer");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d,%d", DeviceDAPBassEnhancer.bass_enable,
                DeviceDAPBassEnhancer.bass_boost, DeviceDAPBassEnhancer.bass_cutoff, DeviceDAPBassEnhancer.bass_width);
        (*row_index)++;
    }

    if (mDAPVirtualBassEnable == 1) {
        sprintf(ConfigParams[*row_index], "%s", "-dap_virtual_bass");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", DeviceDAPVirtualBass.virtual_bass_mode,
                DeviceDAPVirtualBass.virtual_bass_low_src_freq, DeviceDAPVirtualBass.virtual_bass_high_src_freq,
                DeviceDAPVirtualBass.virtual_bass_overall_gain, DeviceDAPVirtualBass.virtual_bass_slope_gain,
                DeviceDAPVirtualBass.virtual_bass_subgains[0], DeviceDAPVirtualBass.virtual_bass_subgains[1],
                DeviceDAPVirtualBass.virtual_bass_subgains[2], DeviceDAPVirtualBass.virtual_bass_low_mix_freq,
                DeviceDAPVirtualBass.virtual_bass_high_mix_freq);
        (*row_index)++;
    }

    if (mVersion == MS12_VERSION_28) {
        sprintf(ConfigParams[*row_index], "%s", "-dap_active_downmix");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDAPActiveDownmix);
        (*row_index)++;

        sprintf(ConfigParams[*row_index], "%s", "-dap_center_spreading_enable");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDAPCenterSpreadEnable);
        (*row_index)++;

        sprintf(ConfigParams[*row_index], "%s", "-dap_modeler");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", mDAPModeler);
        (*row_index)++;

        if (DeviceDAPOptimizer.optimizer_enable == 1) {
            sprintf(ConfigParams[*row_index], "%s", "-dap_optimizer");
            (*row_index)++;
            sprintf(ConfigParams[*row_index], "%d,%d", DeviceDAPOptimizer.optimizer_enable, DeviceDAPOptimizer.opt_nb_bands);
            tmpParam += String8::format("%s", ConfigParams[*row_index]);
            int i = 0;
            for (i = 0; i < DeviceDAPOptimizer.opt_nb_bands; i++) {
                sprintf(ConfigParams[*row_index], ",%d", DeviceDAPOptimizer.opt_band_center_freq[i]);
                tmpParam += String8::format("%s", ConfigParams[*row_index]);
            }
            for (i = 0; i < DeviceDAPOptimizer.opt_nb_bands * 10; i++) {
                sprintf(ConfigParams[*row_index], ",%d", DeviceDAPOptimizer.opt_band_gains[i]);
                tmpParam += String8::format("%s", ConfigParams[*row_index]);
            }
            memcpy(ConfigParams[*row_index], tmpParam.c_str(), strlen(tmpParam.c_str()));
            (*row_index)++;
        }
        tmpParam.clear();
    }

    ALOGV("-%s() line %d\n", __FUNCTION__, __LINE__);
    return 0;
}

//DAP SWITCHES (content specific)
//all run-time
int DolbyMS12ConfigParams::SetDAPContentSwitches(char **ConfigParams, int *row_index)
{
    ALOGV("+%s() line %d\n", __FUNCTION__, __LINE__);
    {
        sprintf(ConfigParams[*row_index], "%s", "-dap_mi_steering");
        (*row_index)++;
        if (mVersion == MS12_VERSION_28) {
            sprintf(ConfigParams[*row_index], "%d,%d,%d,%d,%d", ContentDAPV28MISteering.mi_ieq_enable, ContentDAPV28MISteering.mi_dv_enable, ContentDAPV28MISteering.mi_de_enable, ContentDAPV28MISteering.mi_surround_enable, ContentDAPV28MISteering.mi_virtualizer_enable);
        } else {
            sprintf(ConfigParams[*row_index], "%d", ContentDAPMISteering.mi_enable);
        }
        (*row_index)++;
    }
    /*leveler_setting: 0:OFF 1:ON 2:AUTO*/
    if (ContentDAPLeveler.leveler_enable <= 2) {
        sprintf(ConfigParams[*row_index], "%s", "-dap_leveler");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d", ContentDAPLeveler.leveler_enable, ContentDAPLeveler.leveler_amount);
        (*row_index)++;
    }


    if (ContentDAPIEQ.ieq_enable == 1) {
        String8 tmpParam("");
        sprintf(ConfigParams[*row_index], "%s", "-dap_ieq");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d,%d", ContentDAPIEQ.ieq_enable, ContentDAPIEQ.ieq_amount, ContentDAPIEQ.ieq_nb_bands);
        tmpParam += String8::format("%s", ConfigParams[*row_index]);
        int i = 0;
        for (i = 0; i < ContentDAPIEQ.ieq_nb_bands; i++) {
            sprintf(ConfigParams[*row_index], ",%d", ContentDAPIEQ.ieq_band_center[i]);
            tmpParam += String8::format("%s", ConfigParams[*row_index]);
        }
        for (i = 0; i < ContentDAPIEQ.ieq_nb_bands; i++) {
            sprintf(ConfigParams[*row_index], ",%d", ContentDAPIEQ.ieq_band_target[i]);
            tmpParam += String8::format("%s", ConfigParams[*row_index]);
        }
        memcpy(ConfigParams[*row_index], tmpParam.c_str(), strlen(tmpParam.c_str()));
        (*row_index)++;
    }

    if (mVersion == MS12_VERSION_28) {
        sprintf(ConfigParams[*row_index], "%s", "-dialogue_enhancement");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d", ContentDAPDialogueEnhancer.de_enable ? ContentDAPDialogueEnhancer.de_amount : 0);
        (*row_index)++;
    } else {
        sprintf(ConfigParams[*row_index], "%s", "-dap_dialogue_enhancer");
        (*row_index)++;
        sprintf(ConfigParams[*row_index], "%d,%d", ContentDAPDialogueEnhancer.de_enable, ContentDAPDialogueEnhancer.de_amount);
        (*row_index)++;
    }

    ALOGV("-%s() line %d\n", __FUNCTION__, __LINE__);
    return 0;
}
char *DolbyMS12ConfigParams::QueryDapParameters(const char *key)
{
    std::ostringstream s;
    std::istringstream key_str(key);
    std::string token_str;

    // key is a set of parameters with comma as separator
    while (std::getline(key_str, token_str, ';')) {
        const char *token = token_str.c_str();
        if (!strcmp(token, "dap_surround_decoder_enable")) {
            s << "dap_surround_decoder_enable="
              << mDAPSurDecEnable
              << ";";
        } else if (!strcmp(token, "dap_drc")) {
            s << "dap_drc="
              << mDAPDRCMode
              << ";";
        } else if (!strcmp(token, "dap_bass_enhancer")) {
            s << "dap_bass_enhancer="
              << DeviceDAPBassEnhancer.bass_enable
              << "," << DeviceDAPBassEnhancer.bass_boost
              << "," << DeviceDAPBassEnhancer.bass_cutoff
              << "," << DeviceDAPBassEnhancer.bass_width
              << ";";
        } else if (!strcmp(token, "dap_dialogue_enhancer")) {
            s << "dap_dialogue_enhancer="
              << ContentDAPDialogueEnhancer.de_enable
              << "," << ContentDAPDialogueEnhancer.de_amount
              << ";";
        } else if (!strcmp(token, "dap_graphic_eq")) {
            s << "dap_graphic_eq="
              << DeviceDAPGraphicEQ.eq_enable
              << "," << DeviceDAPGraphicEQ.eq_nb_bands;
            for (int i = 0; i < DeviceDAPGraphicEQ.eq_nb_bands; i++)
                s << "," << DeviceDAPGraphicEQ.eq_band_center[i];
            for (int i = 0; i < DeviceDAPGraphicEQ.eq_nb_bands; i++)
                s << "," << DeviceDAPGraphicEQ.eq_band_target[i];
            s << ";";
        } else if (!strcmp(token, "dap_ieq")) {
            s << "dap_ieq="
              << ContentDAPIEQ.ieq_enable
              << "," << ContentDAPIEQ.ieq_amount
              << "," << ContentDAPIEQ.ieq_nb_bands;
            for (int i = 0; i < ContentDAPIEQ.ieq_nb_bands; i++)
                s << "," << ContentDAPIEQ.ieq_band_center[i];
            for (int i = 0; i < ContentDAPIEQ.ieq_nb_bands; i++)
                s << "," << ContentDAPIEQ.ieq_band_target[i];
            s << ";";
        } else if (!strcmp(token, "dap_gains")) {
            s << "dap_gains="
              << mDAPGains
              << ";";
        } else if (!strcmp(token, "dap_leveler")) {
            s << "dap_leveler="
              << ContentDAPLeveler.leveler_enable
              << "," << ContentDAPLeveler.leveler_amount
              << ";";
        } else if (!strcmp(token, "dap_mi_steering")) {
            s << "dap_mi_steering="
              << ContentDAPMISteering.mi_enable
              << ";";
        } else if (!strcmp(token, "dap_surround_virtualizer")) {
            s << "dap_surround_virtualizer="
              << DeviceDAPSurroundVirtualizer.virtualizer_enable
              << "," << DeviceDAPSurroundVirtualizer.surround_boost
              << ";";
        }
    }

    std::string ret = s.str();
    if (ret.empty()) {
        return strdup("");
    }

    // remove last ';'
    ret.resize(ret.size() - 1);

    // return an alloced c_str, which will be freed out of this function.
    return strdup(ret.c_str());
}

//get dolby ms12 config params
char **DolbyMS12ConfigParams::GetDolbyMS12ConfigParams(int *argc, int arg_type)
{
    ALOGD("+%s()\n", __FUNCTION__);
    char **ConfigParams;
    int *ParamNum;
    switch (arg_type) {
        case MS12_ARG_TYPE_MASTER:
            ConfigParams = mConfigParams;
            ParamNum = &mParamNum;
            break;
        case MS12_ARG_TYPE_RUNTIME:
            ConfigParams = mRuntimeConfigParams;
            ParamNum = &mRuntimeParamNum;
            break;
        case MS12_ARG_TYPE_CODEC:
            ConfigParams = mCodecConfigParams;
            ParamNum = &mCodecParamNum;
            break;
        case MS12_ARG_TYPE_ENC:
            ConfigParams = mEncConfigParams;
            ParamNum = &mEncParamNum;
            break;
        default:
            ConfigParams = NULL;
            ParamNum = NULL;
            break;
    }

    if (argc && ConfigParams) {
        char params_bin[] = "ms12_exec";
        sprintf(ConfigParams[(*ParamNum)], "%s", params_bin);
        (*ParamNum)++;
        SetInputOutputFileName(ConfigParams, ParamNum);
        SetFunctionalSwitches(ConfigParams, ParamNum);
        SetAc4Switches(ConfigParams, ParamNum);
        SetPCMSwitches(ConfigParams, ParamNum);
        SetHEAACSwitches(ConfigParams, ParamNum);
        SetOTTProcessingGraphSwitches(ConfigParams, ParamNum);
        if (mDAPInitMode == DAP_CONTENT_PROC_MODE) {
            SetDAPContentSwitches(ConfigParams, ParamNum);
        }
        if (mDAPInitMode >= DAP_CONTENT_PROC_DEVICE_PROC_MODE) {
            SetDAPDeviceSwitches(ConfigParams, ParamNum, 0);
            SetDAPContentSwitches(ConfigParams, ParamNum);
        }
        *argc = *ParamNum;
        ALOGV("%s() line %d argc %d\n", __FUNCTION__, __LINE__, *argc);
        //here is to check the config params

        int config_params_check = 1;
        if (config_params_check) {
            int i = 0;
            for (i = 0; i < *ParamNum; i++) {
                ALOGI("param #%d: %s\n", i, ConfigParams[i]);
            }
        }
    }

    ALOGD("-%s()", __FUNCTION__);
    return ConfigParams;
}

int DolbyMS12ConfigParams::ms_get_int_array_from_str(char **p_csv_string, int num_el, int *p_vals)
{
    char *endstr;
    int i;

    for (i = 0; i < num_el; i++) {
        int val = strtol(*p_csv_string, &endstr, 0);
        if (*p_csv_string == endstr) {
            return -1;
        }
        p_vals[i] = val;
        *p_csv_string = endstr;
        if (**p_csv_string == ',') {
            (*p_csv_string)++;
        }
    }

    return 0;
}

int DolbyMS12ConfigParams::ms_get_int_from_str(char **p_csv_string, int *p_vals)
{
    char *endstr;
    int val = strtol(*p_csv_string, &endstr, 0);

    if (*p_csv_string == endstr) {
        return -1;
    } else {
        *p_vals = val;
        *p_csv_string = endstr;
        if (**p_csv_string == ',') {
            (*p_csv_string)++;
        }
    }

    return 0;
}

#if 0
char **DolbyMS12ConfigParams::GetDolbyMS12RuntimeConfigParams(int *argc, char *cmd)
{
    ALOGD("+%s()", __FUNCTION__);

    if (argc && mConfigParams) {
        char params_bin[] = "ms12_runtime";
        sprintf(mConfigParams[mParamNum++], "%s", params_bin);
        GetFunctionalSwitchesRuntime(mConfigParams, &mParamNum);
        SetDdplusSwitches(mConfigParams, &mParamNum);
        SetPCMSwitchesRuntime(mConfigParams, &mParamNum);
        SetOTTProcessingGraphSwitchesRuntime(mConfigParams, &mParamNum);
        if (mDAPInitMode) {
            SetDAPDeviceSwitches(mConfigParams, &mParamNum, 1);
            SetDAPContentSwitches(mConfigParams, &mParamNum);
        }
        *argc = mParamNum;
        ALOGV("%s() line %d argc %d\n", __FUNCTION__, __LINE__, *argc);
        //here is to check the config params

        int config_params_check = 1;
        if (config_params_check) {
            int i = 0;
            for (i = 0; i < mParamNum; i++) {
                ALOGD("param #%d: %s\n", i, mConfigParams[i]);
            }
        }
    }

    ALOGD("-%s()", __FUNCTION__);
    return mConfigParams;
}
#endif

char **DolbyMS12ConfigParams::UpdateDolbyMS12RuntimeConfigParams(int *argc, char *cmd)
{
    ALOGV("+%s()", __FUNCTION__);
    ALOGV("ms12 runtime cmd: %s", cmd);

    strcpy(mRuntimeConfigParams[0], "ms12_runtime");

    *argc = 1;
    mRuntimeParamNum = 1;

    std::string token;
    std::istringstream cmd_string(cmd);
    int index = 1, val;
    char *opt = NULL;

    while (cmd_string >> token) {
        strncpy(mRuntimeConfigParams[mRuntimeParamNum], token.c_str(), MAX_ARGV_STRING_LEN);
        mRuntimeConfigParams[mRuntimeParamNum][MAX_ARGV_STRING_LEN - 1] = '\0';
        ALOGV("argv[%d] = %s", mRuntimeParamNum, mRuntimeConfigParams[mRuntimeParamNum]);
        mRuntimeParamNum++;
        (*argc)++;
    }

    while (index < *argc) {
        if (!opt) {
            if ((mRuntimeConfigParams[index][0] == '-') && (mRuntimeConfigParams[index][1] < '0' || mRuntimeConfigParams[index][1] > '9')) {
                opt = mRuntimeConfigParams[index] + 1;
            } else {
                ALOGE("Invalid option sequence, skipped %s", mRuntimeConfigParams[index]);
            }
            index++;
            continue;
        }

        if (strcmp(opt, "u") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 2)) {
                ALOGI("-u DualMonoReproMode: %d", val);
                mDualMonoReproMode = val;
            }
        } else if (strcmp(opt, "b") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 100)) {
                ALOGI("-b DRCBoost: %d", val);
                mDRCBoost = val;
            }
        } else if (strcmp(opt, "bs") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 100)) {
                ALOGI("-bs DRCBoostStereo: %d", val);
                mDRCBoostStereo = val;
            }
        } else if (strcmp(opt, "c") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 100)) {
                ALOGI("-c DRCCut: %d", val);
                mDRCCut = val;
            }
        } else if (strcmp(opt, "cs") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 100)) {
                ALOGI("-cs DRCCutStereo: %d", val);
                mDRCCutStereo = val;
            }
        } else if (strcmp(opt, "dmx") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 2)) {
                ALOGI("-dmx Downmix Mode: %d", val);
                /* Fixme: [he-aac] 2 = ARIB is not used on AOSP */
                mDownmixMode = val;
            }
        } else if (strcmp(opt, "drc") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 1)) {
                ALOGI("-drc DRCModesOfDownmixedOutput: %d", val);
                mDRCModesOfDownmixedOutput = val;
            }
        } else if (strcmp(opt, "at") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 3)) {
                ALOGI("-at AC4Ac: %d", val);
                mAC4Ac = val;
            }
        } else if (strcmp(opt, "xa") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 1)) {
                ALOGI("-xa Associated audio mixing: %d", val);
                mAssociatedAudioMixing = val;
            }
        } else if (strcmp(opt, "xu") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= MIN_USER_CONTROL_VALUES) && (val <= MAX_USER_CONTROL_VALUES)) {
                ALOGI("-xu User control values:[-32 (mute assoc) to 32 (mute main)] %d", val);
                mUserControlVal = val;
            }
        } else if (strcmp(opt, "xs") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 1)) {
                ALOGI("-xs system/application audio mixing: %d", val);
                mSystemAPPAudioMixing = val;
            }
        } else if (strcmp(opt, "pat") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 1)) {
                ALOGI("-pat AC4Pat: %d", val);
                mAC4Pat = val;
            }
        } else if (strcmp(opt, "lang") == 0) {
            ALOGI("-lang AC4Lang: %s", mRuntimeConfigParams[index]);
            strncpy(mAC4Lang, mRuntimeConfigParams[index], 3);
        } else if (strcmp(opt, "lang2") == 0) {
            ALOGI("-lang2 AC4Lang2: %s", mRuntimeConfigParams[index]);
            strncpy(mAC4Lang2, mRuntimeConfigParams[index], 3);
        } else if (strcmp(opt, "ac4_de") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 12)) {
                ALOGI("-ac4_de mAC4De: %d", val);
                mAC4De = val;
            }
        } else if (strcmp(opt, "ac4_pres_group_idx") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 510)) {
                ALOGI("-ac4_pres_group_idx AC4PresGroupIdx: %d", val);
                mAC4PresGroupIdx = val;
            }
        } else if (strcmp(opt, "ac4_short_prog_id") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if (val >= 0) {
                ALOGI("-ac4_short_prog_id AC4ShortProgId: %d", val);
                mAC4ShortProgId = val;
            }
        } else if (strcmp(opt, "dap_surround_decoder_enable") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 1)) {
                ALOGI("-dap_surround_decoder_enable DAPSurDecEnable: %d", val);
                mDAPSurDecEnable = val;
            }
        } else if (strcmp(opt, "dap_drc") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 1)) {
                ALOGI("-dap_drc DAPDRCMode: %d", val);
                mDAPDRCMode = val;
            }
        } else if (strcmp(opt, "dap_bass_enhancer") == 0) {
            int param[4];
            if (sscanf(mRuntimeConfigParams[index], "%d,%d,%d,%d",
                &param[0], &param[1], &param[2], &param[3]) == 4) {
                if ((param[0] >= 0) && (param[0] <= 1))
                    DeviceDAPBassEnhancer.bass_enable = param[0];
                if ((param[1] >= 0) && (param[1] <= 384))
                    DeviceDAPBassEnhancer.bass_boost = param[1];
                if ((param[2] >= 20) && (param[2] <= 20000))
                    DeviceDAPBassEnhancer.bass_cutoff = param[2];
                if ((param[3] >= 2) && (param[3] <= 64))
                    DeviceDAPBassEnhancer.bass_width = param[3];
                ALOGI("-dap_bass_enhancer DeviceDAPBassEnhancer: %d %d %d %d", param[0], param[1], param[2], param[3]);
            }
        } else if (strcmp(opt, "dap_dialogue_enhancer") == 0) {
            int param[2];
            if (sscanf(mRuntimeConfigParams[index], "%d,%d",
                &param[0], &param[1]) == 2) {
                if ((param[0] >= 0) && (param[0] <= 1))
                    ContentDAPDialogueEnhancer.de_enable = param[0];
                if ((param[1] >= 0) && (param[1] <= 16))
                    ContentDAPDialogueEnhancer.de_amount = param[1];
                ALOGI("-dap_dialogue_enhancer ContentDAPDialogueEnhancer: %d %d", param[0], param[1]);
            }
        } else if (strcmp(opt, "dap_graphic_eq") == 0) {
            DAPGraphicEQ eq;
            char *ptr = mRuntimeConfigParams[index];
            if (ms_get_int_from_str(&ptr, &eq.eq_enable) < 0)
                goto eq_error;
            if (ms_get_int_from_str(&ptr, &eq.eq_nb_bands) < 0)
                goto eq_error;
            if (eq.eq_nb_bands > 20)
                goto eq_error;
            if (ms_get_int_array_from_str(&ptr, eq.eq_nb_bands,
                &eq.eq_band_center[0]) < 0)
                goto eq_error;
            if (ms_get_int_array_from_str(&ptr, eq.eq_nb_bands,
                &eq.eq_band_target[0]) < 0)
                goto eq_error;
            DeviceDAPGraphicEQ = eq;
            ALOGI("-dap_graphic_eq DeviceDAPGraphicEQ: %d %d", eq.eq_enable, eq.eq_nb_bands);
        } else if (strcmp(opt, "dap_ieq") == 0) {
            DAPIEQ ieq;
            char *ptr = mRuntimeConfigParams[index];
            if (ms_get_int_from_str(&ptr, &ieq.ieq_enable) < 0)
                goto eq_error;
            if (ms_get_int_from_str(&ptr, &ieq.ieq_amount) < 0)
                goto eq_error;
            if (ms_get_int_from_str(&ptr, &ieq.ieq_nb_bands) < 0)
                goto eq_error;
            if (ieq.ieq_nb_bands > 20)
                goto eq_error;
            if (ms_get_int_array_from_str(&ptr, ieq.ieq_nb_bands,
                &ieq.ieq_band_center[0]) < 0)
                goto eq_error;
            if (ms_get_int_array_from_str(&ptr, ieq.ieq_nb_bands,
                &ieq.ieq_band_target[0]) < 0)
                goto eq_error;
            ContentDAPIEQ = ieq;
            ALOGI("-dap_ieq: %d %d %d", ieq.ieq_enable, ieq.ieq_amount, ieq.ieq_nb_bands);
        } else if (strcmp(opt, "dap_gains") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= -2080) && (val <= 480)) {
                ALOGI("-dap_gains: %d", val);
                mDAPGains = val;
            }
        } else if (strcmp(opt, "dap_leveler") == 0) {
            int param[2];
            if (sscanf(mRuntimeConfigParams[index], "%d,%d",
                &param[0], &param[1]) == 2) {
                if ((param[0] >= 0) && (param[0] <= 2))
                    ContentDAPLeveler.leveler_enable = param[0];
                if ((param[1] >= MIN_DAP_LEVELER) && (param[1] <= MAX_DAP_LEVELER))
                    ContentDAPLeveler.leveler_amount = param[1];
                ALOGI("-dap_leveler: %d %d", param[0], param[1]);
            }
        } else if (strcmp(opt, "dap_mi_steering") == 0) {
            if (mVersion == MS12_VERSION_28) {
                int param[5];
                if (sscanf(mRuntimeConfigParams[index], "%d,%d,%d,%d,%d",
                    &param[0], &param[1], &param[2], &param[3], &param[4]) == 5) {
                    ContentDAPV28MISteering.mi_ieq_enable = param[0];
                    ContentDAPV28MISteering.mi_dv_enable = param[1];
                    ContentDAPV28MISteering.mi_de_enable = param[2];
                    ContentDAPV28MISteering.mi_surround_enable = param[3];
                    ContentDAPV28MISteering.mi_virtualizer_enable = param[4];
                    ALOGI("-dap_mi_steering: %d %d %d %d %d", param[0], param[1], param[2], param[3], param[4]);
                }
            } else {
                val = atoi(mRuntimeConfigParams[index]);
                if ((val >= 0) && (val <= 1)) {
                    ContentDAPMISteering.mi_enable = val;
                    ALOGI("-dap_mi_steering: %d", val);
                }
            }
        } else if (strcmp(opt, "dap_surround_virtualizer") == 0) {
            int param[2];
            if (sscanf(mRuntimeConfigParams[index], "%d,%d",
                &param[0], &param[1]) == 2) {
                if ((param[0] >= 0) && (param[0] <= 2))
                    DeviceDAPSurroundVirtualizer.virtualizer_enable = param[0];
                if ((param[1] >= 0) && (param[1] <= 96))
                    DeviceDAPSurroundVirtualizer.surround_boost = param[1];
                ALOGI("-dap_surround_virtualizer: %d %d", param[0], param[1]);
            }
        } else if (strcmp(opt, "atmos_lock") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            mAtmosLock = val ? true : false;
            ALOGI("-atmos_lock: %d", mAtmosLock);
        } else if (strcmp(opt, "chmod_locking") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 1)) {
                mLockingChannelModeENC = val;
                ALOGI("-chmod_locking: %d", val);
            }
        } else if (strcmp(opt, "full_dap_disable") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            /* 0: DAP enabled, 1: DAP muted, 2: DAP bypassed (raw pcm output) */
            mFullDAPDisable = val;
            ALOGI("-full_dap_disable: %d", mFullDAPDisable);
        } else if (strcmp(opt, "sys_prim_mixgain") == 0) {
            int param[3];
            if (sscanf(mRuntimeConfigParams[index], "%d,%d,%d",
                &param[0], &param[1], &param[2]) == 3) {
                if ((param[0] >= -12288) && (param[0] <= 0))
                    mSysPrimMixGain.target = param[0];
                if ((param[1] >= 0) && (param[1] <= 60000))
                    mSysPrimMixGain.duration = param[1];
                if ((param[2] >= 0) && (param[2] <= 3))
                    mSysPrimMixGain.shape = param[2];
                ALOGI("-sys_prim_mixgain: %d %d %d", param[0], param[1], param[2]);
            }
        } else if (strcmp(opt, "dap_active_downmix") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            mDAPActiveDownmix = val ? true : false;
            ALOGI("-dap_active_downmix: %d", mDAPActiveDownmix);
        } else if (strcmp(opt, "dap_center_spreading_enable") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            mDAPCenterSpreadEnable = val ? true : false;
            ALOGI("-dap_center_spreading_enable: %d", mDAPCenterSpreadEnable);
        } else if (strcmp(opt, "dap_modeler") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            mDAPModeler = val ? true : false;
            ALOGI("-dap_modeler: %d", mDAPModeler);
        } else if (strcmp(opt, "dap_optimizer") == 0) {
            DAPOptimizer op;
            char *ptr = mRuntimeConfigParams[index];
            if (ms_get_int_from_str(&ptr, &op.optimizer_enable) < 0)
                goto eq_error;
            if (ms_get_int_from_str(&ptr, &op.opt_nb_bands) < 0)
                goto eq_error;
            if (op.opt_nb_bands > 20)
                goto eq_error;
            if (ms_get_int_array_from_str(&ptr, op.opt_nb_bands,
                &op.opt_band_center_freq[0]) < 0)
                goto eq_error;
            if (ms_get_int_array_from_str(&ptr, op.opt_nb_bands * 10,
                &op.opt_band_gains[0]) < 0)
                goto eq_error;
            DeviceDAPOptimizer = op;
            ALOGI("-dap_optimizer DeviceDAPOptimizer: %d %d", op.optimizer_enable, op.opt_nb_bands);
        } else if (strcmp(opt, "dap_tuning") == 0) {
            ALOGI("-dap_tuning %s", mRuntimeConfigParams[index]);
            strncpy(mUserDapTuningFile, mRuntimeConfigParams[index], (MS12_DAP_USER_DAT_PATH_LENGTH - 1));
        } else if (strcmp(opt, "rp") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 5)) {
                mCompressorProfile = val;
            }
            ALOGI("-rp mCompressorProfile: %d", mCompressorProfile);
        } else if (strcmp(opt, "enforce_single_oa_element") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 1)) {
                ALOGI("-enforce_single_oa_element mEnforceSingleObjectAudioElement: %d", val);
                mEnforceSingleObjectAudioElement = val;
            }
        } else if (strcmp(opt, "legacy_ddplus_out") == 0) {
            val = atoi(mRuntimeConfigParams[index]);
            if ((val >= 0) && (val <= 1)) {
                ALOGI("-legacy_ddplus_out mIsLegacyDDPOut: %d", val);
                mIsLegacyDDPOut = val;
            }
        } else if (strcmp(opt, "sconf") == 0) {
            ALOGI("-sconf %s", mRuntimeConfigParams[index]);
            strncpy(mUserFlexrStreamConfig, mRuntimeConfigParams[index], (MS12_FLEXR_CONFIG_USER_PATH_LENGTH - 1));
        } else if (strcmp(opt, "dconf") == 0) {
            ALOGI("-dconf %s", mRuntimeConfigParams[index]);
            strncpy(mUserFlexrDeviceConfig, mRuntimeConfigParams[index], (MS12_FLEXR_CONFIG_USER_PATH_LENGTH - 1));
        }

eq_error:
        index++;
        opt = NULL;
    }

    ALOGV("-%s()", __FUNCTION__);
    return mRuntimeConfigParams;
}

#if 0
char **DolbyMS12ConfigParams::GetDolbyMS12RuntimeConfigParams_lite(int *argc)
{
    ALOGD("+%s()", __FUNCTION__);

    if (argc && mConfigParams) {
        char params_bin[] = "ms12_exec";
        sprintf(mConfigParams[mParamNum++], "%s", params_bin);
        SetFunctionalSwitchesRuntime_lite(mConfigParams, &mParamNum);
        *argc = mParamNum;
        ALOGV("%s() line %d argc %d\n", __FUNCTION__, __LINE__, *argc);
        //here is to check the config params

        int config_params_check = 1;
        if (config_params_check) {
            int i = 0;
            for (i = 0; i < mParamNum; i++) {
                ALOGD("param #%d: %s\n", i, mConfigParams[i]);
            }
        }
    }

    ALOGD("-%s()", __FUNCTION__);
    return mConfigParams;
}
#endif

char **DolbyMS12ConfigParams::PrepareConfigParams(int max_raw_size, int max_column_size)
{
    ALOGD("+%s() line %d\n", __FUNCTION__, __LINE__);
    int i = 0;
    int cnt = 0;
    char **ConfigParams = (char **)aml_audio_malloc(sizeof(char *)*max_raw_size);
    if (ConfigParams == NULL) {
        ALOGE("%s::%d, malloc error\n", __FUNCTION__, __LINE__);
        goto Error_Prepare;
    }

    for (i = 0; i < MAX_ARGC; i++) {
        ConfigParams[i] = (char *)aml_audio_malloc(max_column_size);
        if (ConfigParams[i] == NULL) {
            ALOGE("%s() line %d, malloc error\n", __FUNCTION__, __LINE__);
            for (cnt = 0; cnt < i; cnt++) {
                aml_audio_free(ConfigParams[cnt]);
                ConfigParams[cnt] = NULL;
            }
            aml_audio_free(ConfigParams);
            ConfigParams = NULL;
            goto Error_Prepare;
        }
    }
    ALOGD("+%s() line %d\n", __FUNCTION__, __LINE__);
    return ConfigParams;
Error_Prepare:
    ALOGD("-%s() line %d error prepare\n", __FUNCTION__, __LINE__);
    return NULL;
}

void DolbyMS12ConfigParams::CleanupConfigParams(char **ConfigParams, int max_raw_size)
{
    ALOGD("+%s() line %d\n", __FUNCTION__, __LINE__);
    int i = 0;
    for (i = 0; i < max_raw_size; i++) {
        if (ConfigParams[i]) {
            aml_audio_free(ConfigParams[i]);
            ConfigParams[i] = NULL;
        }
    }

    if (ConfigParams) {
        aml_audio_free(ConfigParams);
        ConfigParams = NULL;
    }

    ALOGD("-%s() line %d\n", __FUNCTION__, __LINE__);
    return ;
}

void DolbyMS12ConfigParams::ResetConfigParams(int arg_type)
{
    ALOGV("+%s() line %d\n", __FUNCTION__, __LINE__);
    char **ConfigParams;

    switch (arg_type) {
        case MS12_ARG_TYPE_MASTER:
            ConfigParams = mConfigParams;
            break;
        case MS12_ARG_TYPE_RUNTIME:
            ConfigParams = mRuntimeConfigParams;
            break;
        case MS12_ARG_TYPE_CODEC:
            ConfigParams = mCodecConfigParams;
            break;
        case MS12_ARG_TYPE_ENC:
            ConfigParams = mEncConfigParams;
            break;
        default:
            ConfigParams = NULL;
            break;
    }
    int i = 0;
    if (ConfigParams) {
        for (i = 0; i < MAX_ARGC; i++) {
            if (ConfigParams[i]) {
                memset(ConfigParams[i], 0, MAX_ARGV_STRING_LEN);
            }
        }
    }

    switch (arg_type) {
        case MS12_ARG_TYPE_MASTER:
            mParamNum = 0;
            break;
        case MS12_ARG_TYPE_RUNTIME:
            mRuntimeParamNum = 0;
            break;
        case MS12_ARG_TYPE_CODEC:
            mCodecParamNum = 0;
            break;
        case MS12_ARG_TYPE_ENC:
            mEncParamNum = 0;
            break;
    }
    mHasSystemInput = false;
    mHasAssociateInput = false;
    mMainFlags = 1;

    ALOGV("-%s() line %d\n", __FUNCTION__, __LINE__);
    return;
}

}//end android



