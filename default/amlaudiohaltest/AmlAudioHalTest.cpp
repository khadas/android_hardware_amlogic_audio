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

#define LOG_TAG "AmlAudioHalTest"
#include <system/audio.h>
#include <system/audio_config.h>
#include <utils/Log.h>
#include <media/audiohal/DevicesFactoryHalInterface.h>
#include <media/audiohal/DeviceHalInterface.h>
#include <media/audiohal/StreamHalInterface.h>
#include "AmlAudioHwDevice.h"
#include "AmlAudioStreamOut.h"
#include <stdlib.h>
#include <time.h>

using namespace android;
#define DEFAULT_READ_SIZE 1024
int fp_cur_pos = 0;
long file_length = 0;

enum audio_format {
    FORMAT_PCM16 = 0,
    FORMAT_PCM32,
    FORMAT_DD,
    FORMAT_MAT,
    FORMAT_IEC61937,
    FORMAT_AC4 = 5,
    FORMAT_MP3,
    FORMAT_AAC,
    FORMAT_OGG,
    FORMAT_FLAC,
    FORMAT_DTS = 10,
    FORMAT_PCMFLOAT,
    FORMAT_MAX
};


static const char *format_str[] = {
    "PCM_16",
    "PCM_32",
    "DOLBY DD/DD+",
    "DOLBY MAT",
    "IEC_61937",
    "AC4",
    "MP3",
    "AAC",
    "OGG",
    "FLAC",
    "DTS",
    "PCM_FLOAT"
};

static audio_format_t format_tab[] = {
    AUDIO_FORMAT_PCM_16_BIT,
    AUDIO_FORMAT_PCM_32_BIT,
    AUDIO_FORMAT_AC3,
    AUDIO_FORMAT_MAT,
    AUDIO_FORMAT_IEC61937,
    AUDIO_FORMAT_AC4,
    AUDIO_FORMAT_MP3,
    AUDIO_FORMAT_AAC,
    AUDIO_FORMAT_VORBIS,
    AUDIO_FORMAT_FLAC,
    AUDIO_FORMAT_DTS,
    AUDIO_FORMAT_PCM_FLOAT
};


static int format_is_pcm(int format)
{
    return (format == FORMAT_PCM16) || (format == FORMAT_PCM32);
}


static bool get_file_length(char *file_path) {
    ALOGI("<%s::%d>--[path:%s]", __FUNCTION__, __LINE__, file_path);
    FILE *fp = fopen((const char *)file_path, "r");
    if (fp) {
        fseek(fp,0,SEEK_SET);
        fseek(fp,0,SEEK_END);
        file_length = ftell(fp);
        fseek(fp,0,SEEK_SET);
        ALOGI("<%s::%d>--[file_length:%ld]", __FUNCTION__, __LINE__, file_length);
        fclose(fp);
        fp = NULL;
        return true;
    } else {
        fp = NULL;
        printf("fopen fail file_path:%s \n",file_path);
        ALOGE("fopen fail file_path:%s",file_path);
        return false;
    }
}

static size_t read_data_from_test_file(char *file_path,void *destiny_buffer, size_t length) {
    //ALOGI("<%s::%d>", __FUNCTION__, __LINE__);
    size_t get_data_length = 0;
    int file_eof = 0;

    FILE *fp = fopen((const char *)file_path, "r");
    size_t read_size = (length > 0) ? length : DEFAULT_READ_SIZE;

    if (fp) {
        fseek(fp, fp_cur_pos, SEEK_SET);
        file_eof = feof(fp);
        if (file_eof == 0) {
            get_data_length = fread(destiny_buffer, 1, read_size, fp);
            ALOGI("<%s::%d>--[get_data_length:%zu]--[length:%zu]", __FUNCTION__, __LINE__, get_data_length, length);
            fp_cur_pos = fp_cur_pos + get_data_length;
            ALOGI("fp_cur_pos:%d",fp_cur_pos);
            if (get_data_length < read_size) {
                ALOGI("get_data_length < read_size");
                memset(destiny_buffer, 0, read_size);
            }
            ALOGI("file_length:%ld ",file_length);
            if (fp_cur_pos >= file_length) //read the test data again
                //fp_cur_pos = 0;
                read_size = 0;
        }
        else {
            ALOGI("<%s::%d>--[file to end]", __FUNCTION__, __LINE__);
            read_size = 0;
        }
        fclose(fp);
    }
    else {
        ALOGI("<%s::%d>--[open %s fail, set 0 data]", __FUNCTION__, __LINE__, file_path);
        read_size = 0;
    }
    fp = NULL;
    return read_size;
}

int ObtainInputPara(int argc, char** argv,uint32_t &sampleRate,audio_channel_mask_t &channelMask,audio_format_t &audio_format ){
    int c = -1, ch = 0, format = -1, sr = 0, help = 0;
    const char *optstring = "f:c:r:h";
    while ((c = getopt(argc, argv, optstring)) != -1) {
        switch (c) {
            case 'f':
                format = atoi(optarg);
                break;
            case 'c':
                ch = atoi(optarg);
                break;
            case 'r':
                sr = atoi(optarg);
                break;
            case 'h':
                help = 1;
                break;
			case '?':
                fprintf(stderr, "Error in an argument.\n");
                return -1;
            default:
                return -1;
        }
    }

    if (help == 1) {
        printf("Usage: halplay -f <format> -c <channel number> -r <sample rate> <filename>\n");
        printf("\n-h, 		help\n");
        printf("-f,			sample format\n");
        printf("-c,			channels\n");
        printf("-r,			sample rate\n");
        printf("Recognized sample formats are: 0:PCM16 1:PCM32 2:DD 3:MAT 4:IEC61937 5:AC4 6:MP3 7:AAC 8:OGG 9:FLAC 10:DTS 11:PCM_FLOAT \n");
        printf("Some of these may not be available on selected format\n");
        printf("the * params for PCM16 and PCM32 are:\n");
        printf("-c 1,2,6,8\n");
        printf("-r 32000,44100,48000\n");
        return 1;
    }
    if ((format < 0) || (format >= FORMAT_MAX)) {
        int i;
        fprintf(stderr, "Wrong format, valid format:\n");
        for (i = 0; i < FORMAT_MAX; i++)
            fprintf(stderr, "\t%d: %s\n", i, format_str[i]);
        return -1;
    }

    if (format_is_pcm(format)) {
        if ((ch < 1) || (ch > 8)) {
            fprintf(stderr, "Wrong channel number, valid range [1-8]\n");
            return -1;
        }
        if ((sr != 32000) && (sr != 44100) && (sr != 48000)) {
            fprintf(stderr, "Invalid sample rate, valid options [32000, 44100, 48000]\n");
            return -1;
        }
        if ((ch != 1) && (ch != 2) && (ch != 6) && (ch != 8)) {
            fprintf(stderr, "Invalid channel number, valid options [1, 2, 6, 8]\n");
            return -1;
        }
    }

    audio_format = format_tab[format];

    sampleRate = sr;
    switch (ch) {
        case 1:
            channelMask = AUDIO_CHANNEL_OUT_MONO;
            break;
        case 2:
            channelMask = AUDIO_CHANNEL_OUT_STEREO;
            break;
        case 6:
            channelMask = AUDIO_CHANNEL_OUT_5POINT1;
            break;
        case 8:
            channelMask = AUDIO_CHANNEL_OUT_7POINT1;
            break;
        default:
            channelMask = AUDIO_CHANNEL_OUT_STEREO;
            break;
    }
    printf("-format %d -channelMask %d -sampleRate %d audio_format %#x\n",format,channelMask,sampleRate,audio_format);
    ALOGD("-format %d -channelMask %d -sampleRate %d audio_format %#x",format,channelMask,sampleRate,audio_format);
    return 0;
}

int CreateAudioPatch(){
    return 0;
}

int main(int argc, char** argv) {
    srand(time(nullptr));

    if (argc == 1) {
        printf("Usage: android_halplay -f <format> -c <channel number> -r <sample rate> <filename>\n");
        printf("more param Info: halplay -h\n");
        ALOGD("Usage: android_halplay -f <format> -c <channel number> -r <sample rate> <filename>");
        return 0;
    }
    char *filepath = nullptr;
    filepath = argv[argc-1];
    if (filepath == nullptr) {
        ALOGE("test fail:filepath is null ");
        printf("filepath null\n");
        return -1;
    }
    if (!get_file_length(filepath)) {
        ALOGE("test fail: fopen fail filepath:%s ",filepath);
        return -1;
    }

    const sp<DevicesFactoryHalInterface> mDevicesFactoryHal = DevicesFactoryHalInterface::create();
    ALOGI("DevicesFactoryHalInterface::create succeed");
    sp<DeviceHalInterface> mPrimaryHardwareDev;
    int rc = mDevicesFactoryHal->openDevice(AUDIO_HARDWARE_MODULE_ID_PRIMARY, &mPrimaryHardwareDev);
    if (rc) {
        printf("test fail:loadHwModule() error %d loading primary module", rc);
        ALOGE("test fail:loadHwModule() error %d loading primary module", rc);
        return -1;
    }
    rc = mPrimaryHardwareDev->initCheck();
    if (rc) {
        printf("test fail:loadHwModule() init check error %d for primary module", rc);
        ALOGE("test fail:loadHwModule() init check error %d for primary module", rc);
        return -1;
    }

    AmlAudioHwDevice *audioDevice = new AmlAudioHwDevice(AUDIO_HARDWARE_MODULE_ID_PRIMARY, mPrimaryHardwareDev);

    audio_io_handle_t handle = (audio_io_handle_t)(800 + rand() % 201);
    uint32_t sampleRate = 0;
    audio_channel_mask_t channelMask = AUDIO_CHANNEL_OUT_STEREO;
    audio_format_t audio_format = AUDIO_FORMAT_PCM_16_BIT;
    int status = ObtainInputPara(argc,argv,sampleRate,channelMask,audio_format);//获取输入参数
    if (status == 1) {
        return 0;
    }
    if (status == -1) {
        return -1;
    }

    audio_output_flags_t flags = AUDIO_OUTPUT_FLAG_DIRECT;
    if (audio_format != AUDIO_FORMAT_PCM_16_BIT) {
        ALOGD("add AUDIO_OUTPUT_FLAG_COMPRESS_OFFLOAD flag for audio format: %#x",audio_format);
        flags = (audio_output_flags_t)(flags | AUDIO_OUTPUT_FLAG_COMPRESS_OFFLOAD);
    }

    audio_devices_t  deviceType = AUDIO_DEVICE_OUT_SPEAKER;
    {
        struct audio_port_v7 port = {};
        port.role = AUDIO_PORT_ROLE_SINK;
        port.type = AUDIO_PORT_TYPE_DEVICE;
        port.ext.device.type = AUDIO_DEVICE_OUT_SPEAKER;
        status = audioDevice->hwDevice()->getAudioPort(&port);
        if (status == NO_ERROR) {
            struct audio_port_config portConfig = {};
            portConfig.id = port.id;
            portConfig.role = port.role;
            portConfig.type = port.type;
            portConfig.config_mask = AUDIO_PORT_CONFIG_GAIN;
            portConfig.gain.index = 0;
            portConfig.gain.mode = AUDIO_GAIN_MODE_JOINT;
            portConfig.gain.values[0] = 0; // 0 mB (max volume)
            portConfig.ext.device.type = port.ext.device.type;
            strncpy(portConfig.ext.device.address, port.ext.device.address, AUDIO_DEVICE_MAX_ADDRESS_LEN);

            status_t setPortStatus = audioDevice->hwDevice()->setAudioPortConfig(&portConfig);
            if (setPortStatus == NO_ERROR) {
                ALOGI("Successfully set speaker gain to 0 (max volume)");
            } else {
                ALOGW("Failed to set speaker gain, status = %d", setPortStatus);
            }
        } else {
            ALOGW("Failed to get speaker audio port, status = %d", status);
        }
    }
    struct audio_config halConfig = AUDIO_CONFIG_INITIALIZER;
    halConfig.sample_rate = sampleRate;
    halConfig.channel_mask = channelMask;
    halConfig.format = audio_format;

    const char* address = "";
    AmlAudioStreamOut *outputStream = NULL;
    status = audioDevice->openOutputStream(
             &outputStream,
             handle,
             deviceType,
             &flags,
             &halConfig,
             address);

    if (status != NO_ERROR) {
        printf("test fail:AmlAudioStreamOut::open fail\n");
        ALOGE("test fail: AmlAudioStreamOut::open fail");
        return -1;
    }

    //CreateAudioPatch();

    unsigned char buffer[1024 * 20];
    size_t mBufferSize = 0;
    status = outputStream->stream->getBufferSize(&mBufferSize);
    if (status != NO_ERROR) {
        printf("test fail:AmlAudioStreamOut::getBufferSize fail\n");
        ALOGE("test fail:AmlAudioStreamOut::getBufferSize fail");
        return -1;
    }
    int read_size = 0;
    int actual_write_size = 0;
    ALOGI("argc:%d argv:%s mBufferSize:%zu",argc,argv[1],mBufferSize);

    do {
        read_size = read_data_from_test_file(filepath,(void *)buffer, mBufferSize);
        actual_write_size = outputStream->write((const void *)buffer, read_size);
        ALOGI("actual_write_size:%d, request size:%d", actual_write_size, read_size);
    } while (read_size >0);

    if (outputStream != NULL) {
        delete outputStream;
        outputStream = NULL;
    }
    printf("AmlAudioHalTest finished return %d \n", status);
    ALOGD("AmlAudioHalTest finished return %d ", status);
    return status;
}
