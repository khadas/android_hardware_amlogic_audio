/*
 * Copyright (C) 2012 The Android Open Source Project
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

#define LOG_TAG "audio_hw_hal_usb"
//#define LOG_NDEBUG 0

#include <errno.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/time.h>
#include <unistd.h>

#include <log/log.h>
#include <cutils/list.h>
#include <cutils/str_parms.h>
#include <cutils/properties.h>

#include <hardware/audio.h>
#include <hardware/audio_alsaops.h>
#include <hardware/hardware.h>

#include <system/audio.h>

#include <tinyalsa/asoundlib.h>

#include <audio_utils/channels.h>
#include <audio_utils/format.h>

#include "aml_dump_debug.h"
#include "audio_hal_debug.h"
#include "audio_usb_hal.h"
#include "aml_malloc_debug.h"
#include "aml_android_utils.h"
#include "aml_audio_resample_manager.h"
#include "audio_hw.h"

static void stream_lock_init(struct stream_lock *lock) {
    pthread_mutex_init(&lock->lock, (const pthread_mutexattr_t *) NULL);
    pthread_mutex_init(&lock->pre_lock, (const pthread_mutexattr_t *) NULL);
}

static void stream_lock(struct stream_lock *lock) {
    pthread_mutex_lock(&lock->pre_lock);
    pthread_mutex_lock(&lock->lock);
    pthread_mutex_unlock(&lock->pre_lock);
    /*coverity[missing_unlock]*/
}

static void stream_unlock(struct stream_lock *lock) {
    pthread_mutex_unlock(&lock->lock);
}

static void device_lock(struct usb_audio_device *adev) {
    pthread_mutex_lock(&adev->lock);
}

static int device_try_lock(struct usb_audio_device *adev) {
    return pthread_mutex_trylock(&adev->lock);
}

static void device_unlock(struct usb_audio_device *adev) {
    pthread_mutex_unlock(&adev->lock);
}

/*
 * streams list management
 */
static void adev_add_stream_to_list(
    struct usb_audio_device* adev, struct listnode* list, struct listnode* stream_node) {
    device_lock(adev);

    list_add_tail(list, stream_node);

    device_unlock(adev);
}

static void adev_remove_stream_from_list(
    struct usb_audio_device* adev, struct listnode* stream_node) {
    device_lock(adev);

    list_remove(stream_node);

    device_unlock(adev);
}

/*
 * Extract the card and device numbers from the supplied key/value pairs.
 *   kvpairs    A null-terminated string containing the key/value pairs or card and device.
 *              i.e. "card=1;device=42"
 *   card   A pointer to a variable to receive the parsed-out card number.
 *   device A pointer to a variable to receive the parsed-out device number.
 * NOTE: The variables pointed to by card and device return -1 (undefined) if the
 *  associated key/value pair is not found in the provided string.
 *  Return true if the kvpairs string contain a card/device spec, false otherwise.
 */
static bool parse_card_device_params(const char *kvpairs, int *card, int *device)
{
    struct str_parms * parms = NULL;
    char value[32] = {'\0'};
    int param_val;

    if (kvpairs == NULL || card == NULL || device == NULL) {
        ALOGE("%s  kvpairs:%p  card:%p  device:%p ", __func__, kvpairs, card, device);
        return -1;
    }
    parms = str_parms_create_str(kvpairs);
    // initialize to "undefined" state.
    *card = -1;
    *device = -1;

    param_val = str_parms_get_str(parms, "card", value, sizeof(value));
    if (param_val >= 0) {
        *card = atoi(value);
    }

    param_val = str_parms_get_str(parms, "device", value, sizeof(value));
    if (param_val >= 0) {
        *device = atoi(value);
    }

    str_parms_destroy(parms);

    return *card >= 0 && *device >= 0;
}

static char *device_get_parameters(const alsa_device_profile *profile, const char * keys)
{
    if (profile->card < 0 || profile->device < 0) {
        return strdup("");
    }

    struct str_parms *query = str_parms_create_str(keys);
    struct str_parms *result = str_parms_create();

    /* These keys are from hardware/libhardware/include/audio.h */
    /* supported sample rates */
    if (str_parms_has_key(query, AUDIO_PARAMETER_STREAM_SUP_SAMPLING_RATES)) {
        char* rates_list = profile_get_sample_rate_strs(profile);
        str_parms_add_str(result, AUDIO_PARAMETER_STREAM_SUP_SAMPLING_RATES,
                          rates_list);
        aml_audio_free(rates_list);
    }

    /* supported channel counts */
    if (str_parms_has_key(query, AUDIO_PARAMETER_STREAM_SUP_CHANNELS)) {
        char* channels_list = profile_get_channel_count_strs(profile);
        str_parms_add_str(result, AUDIO_PARAMETER_STREAM_SUP_CHANNELS,
                          channels_list);
        aml_audio_free(channels_list);
    }

    /* supported sample formats */
    if (str_parms_has_key(query, AUDIO_PARAMETER_STREAM_SUP_FORMATS)) {
        char * format_params = profile_get_format_strs(profile);
        str_parms_add_str(result, AUDIO_PARAMETER_STREAM_SUP_FORMATS,
                          format_params);
        aml_audio_free(format_params);
    }
    str_parms_destroy(query);

    char* result_str = str_parms_to_str(result);
    str_parms_destroy(result);

    ALOGV("device_get_parameters = %s", result_str);

    return result_str;
}

/*
 * HAl Functions
 */
/**
 * NOTE: when multiple mutexes have to be acquired, always respect the
 * following order: hw device > out stream
 */

/*
 * IN functions
 */
static uint32_t in_get_sample_rate(const struct audio_stream *stream)
{
    uint32_t rate = proxy_get_sample_rate(&((const struct stream_in *)stream)->proxy);
    ALOGV("in_get_sample_rate() = %d", rate);
    return rate;
}

static int in_set_sample_rate(struct audio_stream *stream __unused, uint32_t rate)
{
    ALOGV("in_set_sample_rate(%d) - NOPE", rate);
    return -ENOSYS;
}

static size_t in_get_buffer_size(const struct audio_stream *stream)
{
    const struct stream_in * in = ((const struct stream_in*)stream);
    return proxy_get_period_size(&in->proxy) * audio_stream_in_frame_size(&(in->stream));
}

static uint32_t in_get_channels(const struct audio_stream *stream)
{
    const struct stream_in *in = (const struct stream_in*)stream;
    return in->hal_channel_mask;
}

static audio_format_t in_get_format(const struct audio_stream *stream)
{
     alsa_device_proxy *proxy = &((struct stream_in*)stream)->proxy;
     audio_format_t format = audio_format_from_pcm_format(proxy_get_format(proxy));
     return format;
}

static int in_set_format(struct audio_stream *stream __unused, audio_format_t format)
{
    ALOGV("in_set_format(%d) - NOPE", format);

    return -ENOSYS;
}

static int in_standby(struct audio_stream *stream)
{
    struct stream_in *in = (struct stream_in *)stream;
    struct usb_audio_device *usb_device = in->adev;

#ifdef SUPPORT_KARAOKE
    struct kara_manager *karaoke = &usb_device->karaoke;
    if (in->echo_reference) {
        ALOGD("%s() - stop echo_reference", __func__);
        /* stop reading from echo reference */
        in->echo_reference->read(in->echo_reference, NULL);
        put_echo_reference(karaoke, in->echo_reference);
        in->echo_reference = NULL;
    }
    if (karaoke_get_on(karaoke) || karaoke_get_start(karaoke)) {
        ALOGI("%s stop karaoke record!", __func__);
        return 0;
    }
#endif

    stream_lock(&in->lock);
    if (!in->standby) {
        device_lock(in->adev);
        proxy_close(&in->proxy);
        device_unlock(in->adev);
        in->standby = true;
    }

    stream_unlock(&in->lock);

    return 0;
}

static int in_dump(const struct audio_stream *stream, int fd)
{
  const struct stream_in* in_stream = (const struct stream_in*)stream;
  if (in_stream != NULL) {
      dprintf(fd, "Input Profile:\n");
      profile_dump(in_stream->profile, fd);

      dprintf(fd, "Input Proxy:\n");
      proxy_dump(&in_stream->proxy, fd);
  }

  return 0;
}

static int in_set_parameters(struct audio_stream *stream, const char *kvpairs)
{
    ALOGV("++in_set_parameters() keys:%s", kvpairs);

    struct stream_in *in = (struct stream_in *)stream;

    int ret_value = 0;
    int card = -1;
    int device = -1;

    if (!parse_card_device_params(kvpairs, &card, &device)) {
        // nothing to do
        return ret_value;
    }

    stream_lock(&in->lock);
    device_lock(in->adev);

    if (card >= 0 && device >= 0 && !profile_is_cached_for(in->profile, card, device)) {
        /* cannot read pcm device info if playback is active, or more than one open stream */
        if (!in->standby || in->adev->inputs_open > 1)
            ret_value = -ENOSYS;
        else {
            int saved_card = in->profile->card;
            int saved_device = in->profile->device;
            in->adev->in_profile.card = card;
            in->adev->in_profile.device = device;
            ret_value = profile_read_device_info(&in->adev->in_profile) ? 0 : -EINVAL;
            if (ret_value != 0) {
                in->adev->in_profile.card = saved_card;
                in->adev->in_profile.device = saved_device;
            }
        }
    }

    device_unlock(in->adev);
    stream_unlock(&in->lock);

    ALOGV("--in_set_parameters() ret_value:%d", ret_value);
    return ret_value;
}

static char * in_get_parameters(const struct audio_stream *stream, const char *keys)
{
    struct stream_in *in = (struct stream_in *)stream;
    //struct usb_audio_device *usb_device = in->adev;
    //struct kara_manager *karaoke = &usb_device->karaoke;

    ALOGV("++in_get_parameters() keys:%s", keys);

    stream_lock(&in->lock);
    device_lock(in->adev);

    char * params_str =  device_get_parameters(in->profile, keys);

    device_unlock(in->adev);
    stream_unlock(&in->lock);

    ALOGV("--in_get_parameters() keys:%s", keys);

    return params_str;
}

static int in_add_audio_effect(const struct audio_stream *stream __unused, effect_handle_t effect __unused)
{
    return 0;
}

static int in_remove_audio_effect(const struct audio_stream *stream __unused, effect_handle_t effect __unused)
{
    return 0;
}

/* get connected device of stream */
static audio_devices_t in_get_device(const struct audio_stream *stream){
    struct stream_in *in = (struct stream_in *)stream;
    return in->device | AUDIO_DEVICE_BIT_IN;
}

static int in_set_gain(struct audio_stream_in *stream __unused, float gain __unused)
{
    return 0;
}

static uint32_t in_get_input_frames_lost (struct audio_stream_in *stream __unused)
{
    return 0;
}

static int in_get_capture_position(const struct audio_stream_in *stream,
                                   int64_t *frames, int64_t *time)
{
    struct stream_in *in = (struct stream_in *)stream; // discard const qualifier
    stream_lock(&in->lock);

    const alsa_device_proxy *proxy = &in->proxy;
    const int ret = proxy_get_capture_position(proxy, frames, time);

    stream_unlock(&in->lock);
    return ret;
}

static int in_get_active_microphones(const struct audio_stream_in *stream __unused,
                                     struct audio_microphone_characteristic_t *mic_array __unused,
                                     size_t *mic_count __unused) {
    return -ENOSYS;
}

static int in_set_microphone_direction(const struct audio_stream_in *stream __unused,
                                           audio_microphone_direction_t dir __unused) {
    return -ENOSYS;
}

static int in_set_microphone_field_dimension(const struct audio_stream_in *stream __unused, float zoom __unused) {
    return -ENOSYS;
}

#ifdef SUPPORT_KARAOKE
static int read_from_kara_buffer(struct audio_stream_in *stream, void *buffer, size_t bytes)
{
    struct stream_in *in = (struct stream_in *)stream;
    struct usb_audio_device *usb_device = in->adev;
    struct kara_manager *kara = &usb_device->karaoke;
    int rate_req = proxy_get_sample_rate(&in->proxy);
    int channels_req = proxy_get_channel_count(&in->proxy);
    enum pcm_format format_proxy = proxy_get_format(&in->proxy);
    audio_format_t format_req = audio_format_from_pcm_format(format_proxy);
    int frame_size = channels_req * pcm_format_to_bits(format_proxy) / 8;
    int frames = bytes / frame_size;

    if (!in->echo_reference) {
        in->echo_reference = get_echo_reference(kara,
                format_req, channels_req, rate_req);
    }

    if (in->echo_reference) {
        struct echo_reference_buffer b;
        memset(&b, 0, sizeof(b));
        b.raw = buffer;
        b.frame_count = frames;
        in->echo_reference->read(in->echo_reference, &b);
    } else {
        memset(buffer, 0, bytes);
    }

    return bytes;
}
#endif

/* must be called with hw device and output stream mutexes locked */
static int start_usb_input_stream(struct stream_in *in)
{
    ALOGV("start_input_stream(card:%d device:%d)", in->profile->card, in->profile->device);

    return proxy_open(&in->proxy);
}

/* TODO mutex stuff here (see out_write) */
static ssize_t in_read(struct audio_stream_in *stream, void* buffer, size_t bytes)
{
    size_t num_read_buff_bytes = 0;
    void * read_buff = buffer;
    void * out_buff = buffer;
    int ret = 0;
    struct stream_in * in = (struct stream_in *)stream;
    struct usb_audio_device *usb_device = in->adev;
    struct aml_audio_device *adev = (struct aml_audio_device *)usb_device->adev_primary;
    bool read_from_karaoke = false;

#ifdef SUPPORT_KARAOKE
    struct kara_manager *karaoke = &usb_device->karaoke;
    kara_record_type_t record_type = KARA_RECORD_TYPE_MIC_ORIGINAL; // default original
    if (!karaoke_get_mic_record(karaoke)) {
        karaoke_set_mic_record(karaoke, true);
    }
    if (karaoke_get_on(karaoke) || karaoke_get_start(karaoke)) {
        /* recorder need free usb mic when karaoke on */
        if (!in->standby) {
            //device_lock(in->adev);
            proxy_close(&in->proxy);
            //device_unlock(in->adev);
            in->standby = true;
            karaoke_set_enable(karaoke, true);
            AM_LOGD("karaoke is on, audio record stream do standby!");
        }
        read_from_karaoke = true;
    }
#endif

    if (!read_from_karaoke) {
        stream_lock(&in->lock);
        if (in->standby) {
            device_lock(in->adev);
            ret = start_usb_input_stream(in);
            device_unlock(in->adev);
            if (ret != 0) {
                goto err;
            }
            in->standby = false;
        }
    }

    /*
     * OK, we need to figure out how much data to read to be able to output the requested
     * number of bytes in the HAL format (16-bit, stereo).
     */
    num_read_buff_bytes = bytes;
    int num_device_channels = proxy_get_channel_count(&in->proxy); /* what we told Alsa */
    int num_req_channels = in->hal_channel_count; /* what we told AudioFlinger */

    if (num_device_channels != num_req_channels) {
        num_read_buff_bytes = (num_device_channels * num_read_buff_bytes) / num_req_channels;
    }

    /* Setup/Realloc the conversion buffer (if necessary). */
    if (num_read_buff_bytes != bytes) {
        if (num_read_buff_bytes > in->conversion_buffer_size) {
            /*TODO Remove this when AudioPolicyManger/AudioFlinger support arbitrary formats
              (and do these conversions themselves) */
            in->conversion_buffer_size = num_read_buff_bytes;
            in->conversion_buffer = aml_audio_realloc(in->conversion_buffer, in->conversion_buffer_size);
        }
        read_buff = in->conversion_buffer;
    }

    if (!read_from_karaoke) {
        ret = proxy_read(&in->proxy, read_buff, num_read_buff_bytes);
    } else {
        int ret_kara = 0;
#ifdef SUPPORT_KARAOKE
        /* original mic data read by karaoke manager */
        if (record_type == KARA_RECORD_TYPE_MIC_ORIGINAL) {
            if (karaoke_get_mic_record(karaoke)) {
                ret_kara = karaoke->read(karaoke, read_buff, num_read_buff_bytes);
            }
         /* data after volume process in karaoke manager */
        } else if (record_type == KARA_RECORD_TYPE_MIC_AFTER_VOLUME) {
            ret_kara = read_from_kara_buffer(stream, read_buff, num_read_buff_bytes);
        }
        if (ret_kara > 0 && get_debug_value(AML_DUMP_AUDIOHAL_IN)) {
            aml_dump_audio_bitstreams("/data/audio/in_read_usb_from_kara.raw", read_buff, num_read_buff_bytes);
        }
#endif
        ret = (ret_kara == num_read_buff_bytes)? 0:-1;
    }

    if (ret == 0) {
        if (num_device_channels != num_req_channels) {
            // ALOGV("channels dev:%d req:%d", num_device_channels, num_req_channels);

            out_buff = buffer;
            /* Num Channels conversion */
            if (num_device_channels != num_req_channels) {
                audio_format_t audio_format = in_get_format(&(in->stream.common));
                unsigned sample_size_in_bytes = audio_bytes_per_sample(audio_format);

                num_read_buff_bytes =
                    adjust_channels(read_buff, num_device_channels,
                                    out_buff, num_req_channels,
                                    sample_size_in_bytes, num_read_buff_bytes);
            }
        }

        /* no need to acquire in->adev->lock to read mic_muted here as we don't change its state */
        if (num_read_buff_bytes > 0 && adev->mic_mute)
            memset(buffer, 0, num_read_buff_bytes);
    } else {
        num_read_buff_bytes = 0; // reset the value after USB headset is unplugged
    }

    if (num_read_buff_bytes > 0 && get_debug_value(AML_DUMP_AUDIOHAL_IN)) {
        aml_dump_audio_bitstreams("/data/audio/in_read_usb.raw", buffer, num_read_buff_bytes);
    }

err:
    if (!read_from_karaoke) {
        stream_unlock(&in->lock);
    }
    return num_read_buff_bytes;
}

int adev_open_usb_input_stream(struct usb_audio_device *hw_dev,
                               audio_devices_t devices,
                               struct audio_config *config,
                               struct audio_stream_in **stream_in,
                               const char *address)
{
    AM_LOGI("enter, dev:%#x ch:%#x rate:%d format:%#x",devices,
        config->channel_mask, config->sample_rate, config->format);

    /* Pull out the card/device pair */
    int32_t card, device;
    struct aml_audio_device *adev = (struct aml_audio_device *)hw_dev->adev_primary;

    if (!parse_card_device_params(address, &card, &device)) {
        ALOGW("%s fail - invalid address %s", __func__, address);
        *stream_in = NULL;
        return -EINVAL;
    }

#ifdef SUPPORT_KARAOKE
    struct kara_manager *karaoke = &hw_dev->karaoke;
    /* if karaoke is enable, free hardware for usb hal */
    if (karaoke_get_enable(karaoke) || karaoke_get_start(karaoke)) {
        karaoke_set_enable(karaoke, false);
        karaoke_close(karaoke);
    }
#endif

    struct stream_in * const in = (struct stream_in *)aml_audio_calloc(1, sizeof(struct stream_in));
    if (in == NULL) {
        *stream_in = NULL;
        return -ENOMEM;
    }

    /* setup function pointers */
    in->stream.common.get_sample_rate = in_get_sample_rate;
    in->stream.common.set_sample_rate = in_set_sample_rate;
    in->stream.common.get_buffer_size = in_get_buffer_size;
    in->stream.common.get_channels = in_get_channels;
    in->stream.common.get_format = in_get_format;
    in->stream.common.set_format = in_set_format;
    in->stream.common.standby = in_standby;
    in->stream.common.dump = in_dump;
    in->stream.common.set_parameters = in_set_parameters;
    in->stream.common.get_parameters = in_get_parameters;
    in->stream.common.add_audio_effect = in_add_audio_effect;
    in->stream.common.remove_audio_effect = in_remove_audio_effect;
    in->stream.common.get_device = in_get_device;

    in->stream.set_gain = in_set_gain;
    in->stream.read = in_read;
    in->stream.get_input_frames_lost = in_get_input_frames_lost;
    in->stream.get_capture_position = in_get_capture_position;

    in->stream.get_active_microphones = in_get_active_microphones;
    in->stream.set_microphone_direction = in_set_microphone_direction;
    in->stream.set_microphone_field_dimension = in_set_microphone_field_dimension;

    stream_lock_init(&in->lock);

    in->adev = (struct usb_audio_device *)hw_dev;
    device_lock(in->adev);

    in->profile = &in->adev->in_profile;
    in->device = devices;

    struct pcm_config proxy_config;
    memset(&proxy_config, 0, sizeof(proxy_config));

    int ret = 0;
    /* Check if an input stream is already open */
    if (in->adev->inputs_open > 0) {
        if (!profile_is_cached_for(in->profile, card, device)) {
            ALOGW("%s fail - address card:%d device:%d doesn't match existing profile",
                    __func__, card, device);
            ret = -EINVAL;
        }
    } else {
        /* Read input profile only if necessary */
        in->adev->in_profile.card = card;
        in->adev->in_profile.device = device;
        if (!profile_read_device_info(&in->adev->in_profile)) {
            ALOGW("%s fail - cannot read profile", __func__);
            ret = -EINVAL;
        }
    }
    if (ret != 0) {
        device_unlock(in->adev);
        aml_audio_free(in);
        *stream_in = NULL;
        return ret;
    }

    /* Rate */
    if (config->sample_rate == 0) {
        config->sample_rate = profile_get_default_sample_rate(in->profile);
    }

    if (profile_is_sample_rate_valid(in->profile, config->sample_rate)) {
        proxy_config.rate = config->sample_rate;
    } else {
        proxy_config.rate = config->sample_rate = profile_get_default_sample_rate(in->profile);
        ret = -EINVAL;
    }
    device_unlock(in->adev);

    /* Format */
    if (config->format == AUDIO_FORMAT_DEFAULT) {
        proxy_config.format = profile_get_default_format(in->profile);
        config->format = audio_format_from_pcm_format(proxy_config.format);
    } else {
        enum pcm_format fmt = pcm_format_from_audio_format(config->format);
        if (profile_is_format_valid(in->profile, fmt)) {
            proxy_config.format = fmt;
        } else {
            proxy_config.format = profile_get_default_format(in->profile);
            config->format = audio_format_from_pcm_format(proxy_config.format);
            ret = -EINVAL;
        }
    }

    /* Channels */
    bool calc_mask = false;
    if (config->channel_mask == AUDIO_CHANNEL_NONE) {
        /* query case */
        in->hal_channel_count = profile_get_default_channel_count(in->profile);
        calc_mask = true;
    } else {
        /* explicit case */
        in->hal_channel_count = audio_channel_count_from_in_mask(config->channel_mask);
    }

    /* The Framework is currently limited to no more than this number of channels */
    if (in->hal_channel_count > FCC_8) {
        in->hal_channel_count = FCC_8;
        calc_mask = true;
    }

    if (calc_mask) {
        /* need to calculate the mask from channel count either because this is the query case
         * or the specified mask isn't valid for this device, or is more then the FW can handle */
        in->hal_channel_mask = in->hal_channel_count <= FCC_2
            /* position mask for mono & stereo */
            ? audio_channel_in_mask_from_count(in->hal_channel_count)
            /* otherwise indexed */
            : audio_channel_mask_for_index_assignment_from_count(in->hal_channel_count);

        // if we change the mask...
        if (in->hal_channel_mask != config->channel_mask &&
            config->channel_mask != AUDIO_CHANNEL_NONE) {
            config->channel_mask = in->hal_channel_mask;
            ret = -EINVAL;
        }
    } else {
        in->hal_channel_mask = config->channel_mask;
    }

    if (ret == 0) {
        // Validate the "logical" channel count against support in the "actual" profile.
        // if they differ, choose the "actual" number of channels *closest* to the "logical".
        // and store THAT in proxy_config.channels
        proxy_config.channels =
                profile_get_closest_channel_count(in->profile, in->hal_channel_count);
#if (ANDROID_PLATFORM_SDK_VERSION > 33) || (ANDROID_PLATFORM_SDK_VERSION == 33 \
            && (ANDROID_PLATFORM_SDK_EXTENSION_VERSION >= 5))
        ret = proxy_prepare(&in->proxy, in->profile, &proxy_config, false);
#else
        ret = proxy_prepare(&in->proxy, in->profile, &proxy_config);
#endif
        if (ret == 0) {
            in->standby = true;

            in->conversion_buffer = NULL;
            in->conversion_buffer_size = 0;

            *stream_in = &in->stream;

            /*re config period size by vendor*/
            unsigned int vendor_period_size = aml_usb_reconfig_period_size(in->proxy.alsa_config.period_size,
                                                                           in->proxy.alsa_config.rate, false);
            in->proxy.alsa_config.period_size = vendor_period_size;
            AM_LOGI("usb reconfig period_size = %d", in->proxy.alsa_config.period_size);

            /* Save this for adev_dump() */
            //adev_add_stream_to_list(in->adev, &in->adev->input_stream_list, &in->list_node);
        } else {
            ALOGW("proxy_prepare error %d", ret);
            unsigned channel_count = proxy_get_channel_count(&in->proxy);
            config->channel_mask = channel_count <= FCC_2
                ? audio_channel_in_mask_from_count(channel_count)
                : audio_channel_mask_for_index_assignment_from_count(channel_count);
            config->format = audio_format_from_pcm_format(proxy_get_format(&in->proxy));
            config->sample_rate = proxy_get_sample_rate(&in->proxy);
        }
    }

    if (ret != 0) {
        // Deallocate this stream on error, because AudioFlinger won't call
        // adev_close_input_stream() in this case.
        *stream_in = NULL;
        aml_audio_free(in);
        goto Exit;
    }

    device_lock(in->adev);
    ++in->adev->inputs_open;
    device_unlock(in->adev);

#ifdef SUPPORT_KARAOKE
    /* init karaoke and set profile to karaoke*/
    if (profile_is_valid(&hw_dev->in_profile)) {
        /* input and output type are already defined by karaoke_project_init with json config */
        kara_input_type_t kara_input_type = karaoke_get_input_type(&hw_dev->karaoke);
        kara_output_type_t kara_output_type = karaoke_get_output_type(&hw_dev->karaoke);
        karaoke_init(&hw_dev->karaoke, &hw_dev->in_profile, &in->proxy.alsa_config, kara_input_type, kara_output_type);
    }

    /* set karaoke_enable true */
    karaoke_set_enable(karaoke, true);
#endif

    in->adev->stream_in = (struct audio_stream_in *)in; // check when close

Exit:
    if (ret == 0) {
        AM_LOGI("exit, stream = %p, ret = %d", in->adev->stream_in, ret);
    }
    return ret;
}

void adev_close_usb_input_stream(struct audio_stream_in *stream)
{
    struct stream_in *in = (struct stream_in *)stream;

    AM_LOGI("enter, stream = %p", in);

    //adev_remove_stream_from_list(in->adev, &in->list_node);

    device_lock(in->adev);
    --in->adev->inputs_open;
    LOG_ALWAYS_FATAL_IF(in->adev->inputs_open < 0,
            "invalid inputs_open: %d", in->adev->inputs_open);
    device_unlock(in->adev);

    /* Close the pcm device */
    in_standby(&stream->common);

    aml_audio_free(in->conversion_buffer);

    in->adev->stream_in = NULL;

    aml_audio_free(stream);

    AM_LOGI("exit");

    return;
}

// out_write -> goto MS12lib decode -> usb write

/*
 * another way
 * out_write_new -> MS decoder/path -> hw_write -> usb write
 *
 *                                                               +------------+
 *                                                           +-> | alsa write |
 *                                                           |   +------------+
 *                                                           |
 * +---------------+    +-----------------+    +----------+  |   +-----------+
 * | out_write_new | -> | MS decoder/path | -> | hw_write | -+-> | usb write |
 * +---------------+    +-----------------+    +----------+  |   +-----------+
 *                                                           |
 *                                                           |   +------------+
 *                                                           +-> | a2dp write |
 *                                                               +------------+
 */




int usb_out_profile_init(struct usb_out *out, struct pcm_config *config, char *address)
{
    int ret;
    AM_LOGI("out=%p config=%p address=%p/%s",
            out, config, address, address ? address : "nil");
    // usb output config
    profile_init(&out->profile, PCM_OUT);
    parse_card_device_params(address, &out->profile.card, &out->profile.device);
    AM_LOGI("card=%d device=%d", out->profile.card, out->profile.device);
    if (out->profile.card == -1 || out->profile.device == -1) {
        return -1;
    }
    profile_read_device_info(&out->profile);

    int default_rate = 48000; /** MS12 output path, default output 48kHz; Perfer 48kHz */
    if (profile_is_sample_rate_valid(&out->profile, default_rate)) {
        out->proxy_config.rate = default_rate;
    } else {
        out->proxy_config.rate = profile_get_default_sample_rate(&out->profile);
    }

    out->proxy_config.format = profile_get_default_format(&out->profile);
    out->proxy_config.channels = profile_get_default_channel_count(&out->profile);
    out->proxy_config.period_count = config->period_count; // for pcm config comparing
    out->proxy_config.period_size = config->period_size;
    out->proxy_config.silence_size = config->silence_size;

#if (ANDROID_PLATFORM_SDK_VERSION > 33) || (ANDROID_PLATFORM_SDK_VERSION == 33 \
            && (ANDROID_PLATFORM_SDK_EXTENSION_VERSION >= 5))
    ret = proxy_prepare(&out->proxy, &out->profile, &out->proxy_config, false /* exact match */);
#else
    ret = proxy_prepare(&out->proxy, &out->profile, &out->proxy_config);
#endif
    // proxy_prepare doesn't update its alsa_config's period
    // manually update here
    out->proxy.alsa_config.period_count = config->period_count;
    out->proxy.alsa_config.period_size = config->period_size;
    AM_LOGI("tag=usb address=%s card=%d device=%d rate=%d format=%d ch=%d period=%d*%d ret=%d",
            address, out->profile.card, out->profile.device,
            out->proxy_config.rate, out->proxy_config.format, out->proxy_config.channels,
            out->proxy_config.period_size, out->proxy_config.period_count,
            ret);
    return 0;
}

struct usb_out *usb_out_open(struct pcm_config *config, // rate, format, channel
                             char *address) // card, device
{
    if (address == NULL) {
        AM_LOGE("fail to open usb without valid address");
        return NULL;
    }
    int ret = 0;
    struct usb_out *out = calloc(1, sizeof(struct usb_out));
    if (out == NULL) {
        return NULL;
    }

    out->hal_config = *config;
    out->usb_resample_handle = NULL;

    ret = usb_out_profile_init(out, config, address);
    if (ret != 0) {
        AM_LOGE("fail to init usb profile");
        free(out);
        return NULL;
    }

    ret = proxy_open(&out->proxy);
    if (ret < 0) {
        AM_LOGE("fail to open proxy");
        free(out);
        return NULL;
    }

    size_t i;
    for (i = 0; i != MID_BUFFER_NUM; i++) {
        out->mid_buffer[i] = NULL;
        out->mid_buffer_size[i] = 0;
    }
    return out;
}

void usb_out_close(struct usb_out *out)
{
    AM_LOGI("out=%p", out);
    proxy_close(&out->proxy);
    size_t i;
    for (i = 0; i != MID_BUFFER_NUM; i++) {
        if (out->mid_buffer[i] != 0) {
            free(out->mid_buffer[i]);
            out->mid_buffer_size[i] = 0;
        }
    }
    if (out->usb_resample_handle) {
        aml_audio_resample_close(out->usb_resample_handle);
        out->usb_resample_handle = NULL;
    }
    free(out);
}

bool usb_profile_changed(struct usb_out *out, audio_config_base_t*cfg)
{
    if (out == NULL) {
        return false;
    }
    return (out->hal_config.channels != audio_channel_count_from_out_mask(cfg->channel_mask) ||
            out->hal_config.format != pcm_format_from_audio_format(cfg->format) ||
            out->hal_config.rate != cfg->sample_rate);
}

static ssize_t usb_data_resample_process(struct usb_out *out,
            const void *buffer, size_t bytes, const void **output_buffer) {
    if (out == NULL || buffer == NULL || bytes == 0)
        return 0;
    ssize_t out_bytes = bytes;
    *output_buffer = buffer;

    if (out->usb_resample_handle == NULL || out->usb_resample_handle->resample_config.input_sr != out->hal_config.rate) {
        audio_resample_config_t resample_cfg;
        resample_cfg.aformat   = audio_format_from_pcm_format(out->proxy_config.format);
        resample_cfg.channels  = out->proxy_config.channels;
        resample_cfg.input_sr  = out->hal_config.rate;
        resample_cfg.output_sr = out->proxy_config.rate;
        if (out->usb_resample_handle == NULL) {
            AM_LOGI("resample init, rate: %u -> %u, ch:%d format=%x", resample_cfg.input_sr, resample_cfg.output_sr,
                resample_cfg.channels, resample_cfg.aformat);
            int ret = aml_audio_resample_init(&out->usb_resample_handle, AML_AUDIO_SIMPLE_RESAMPLE, &resample_cfg);
            if (ret < 0) {
                AM_LOGE("Resampler is failed initialization !!!");
                return 0;
            }
        } else {
            AM_LOGI("resample reconfig, input_sr changed %u -> %u", out->usb_resample_handle->resample_config.input_sr, out->hal_config.rate);
            memcpy(&out->usb_resample_handle->resample_config, &resample_cfg, sizeof(audio_resample_config_t));
            aml_audio_resample_reset(out->usb_resample_handle);
        }
    }
    if (!aml_audio_resample_process(out->usb_resample_handle, (void *)buffer, out_bytes)) {
        out_bytes = out->usb_resample_handle->resample_size;
        *output_buffer = out->usb_resample_handle->resample_buffer;
    }
    return out_bytes;
}

ssize_t usb_out_write(struct usb_out *out, const void *buffer, size_t bytes)
{
    int ret;
    const void *wr_buf = NULL;
    wr_buf = buffer;
    size_t fr = bytes_to_frames(&out->hal_config, bytes);
    if (aml_get_debug_value()) {
        AM_LOGI("out=%p buffer=%p bytes=%zu fr=%zu", out, buffer, bytes, fr);
    }
    if (get_debug_value(AML_DUMP_AUDIOHAL_USB)) {
        aml_dump_audio_bitstreams("/data/audio/usb.raw", buffer, bytes);
    }
    /* mute usb output */
    if (out->mute_flag) {
        memset((void *)buffer, 0, bytes);
    }
    int i = 0;
    struct pcm_config cfg = out->hal_config, *st_cfg = &cfg;
    if (st_cfg->format != out->proxy_config.format) {
        struct pcm_config t = *st_cfg;
        t.format = out->proxy_config.format;
        out->mid_buffer[i] = chk_alloc(out->mid_buffer[i], &out->mid_buffer_size[i],
                                       fr * bytes_per_frame(&t));

        memcpy_by_audio_format(out->mid_buffer[i], audio_format_from_pcm_format(out->proxy_config.format), /*dst*/
                               wr_buf, audio_format_from_pcm_format(st_cfg->format), /* src */
                               fr * st_cfg->channels);

        AM_LOGV("format %d,%d -> %d,%d buffer %p,%zu -> %p,%zu",
                st_cfg->format, audio_format_from_pcm_format(st_cfg->format),
                out->proxy_config.format, audio_format_from_pcm_format(out->proxy_config.format),
                wr_buf, bytes, out->mid_buffer[i], out->mid_buffer_size[i]);
        wr_buf = out->mid_buffer[i];
        bytes = out->mid_buffer_size[i];
        st_cfg->format = out->proxy_config.format;
        i++;
        if (get_debug_value(AML_DUMP_AUDIOHAL_USB)) {
            aml_dump_audio_bitstreams("/data/audio/usb1.raw", wr_buf, bytes);
        }
    }
    if (st_cfg->channels != out->proxy_config.channels) {
        out->mid_buffer[i] = chk_alloc(out->mid_buffer[i], &out->mid_buffer_size[i],
                                       fr * bytes_per_frame(&out->proxy_config));

        size_t sz = audio_bytes_per_sample(audio_format_from_pcm_format(st_cfg->format));
        /* adjust_channels select data from first channel of in_buffer
           channels of source data could be 2 or 8 when audio hal call usb_out_write
           when source data is 2ch: select 0/1 channels with (void *)buffer
           when source data is 8ch: select 2/3 channels (spdif) with (void *)((char *)buffer + 2 * sz)
        */
        void *ch_start_temp = (void *)wr_buf; /* select from No.0 channel because src is 2ch currently */
        if (8 == st_cfg->channels) {
            ch_start_temp = (void *)((char *)buffer + 2 * sz); /* select from No.2 channel when src is 8ch */
        }
        adjust_channels(ch_start_temp, st_cfg->channels, /* src*/
                        out->mid_buffer[i], out->proxy_config.channels, /* dst*/
                        sz, bytes);

        AM_LOGV("ch %d -> %d, buffer %p,%zu -> %p,%zu sz=%zu bytes=%zu",
                st_cfg->channels, out->proxy_config.channels,
                wr_buf, bytes, out->mid_buffer[i], out->mid_buffer_size[i],
                sz, bytes);
        wr_buf = out->mid_buffer[i];
        bytes = out->mid_buffer_size[i];
        st_cfg->channels = out->proxy_config.channels;
        if (get_debug_value(AML_DUMP_AUDIOHAL_USB)) {
            aml_dump_audio_bitstreams("/data/audio/usb_adjust_channels.raw", wr_buf, bytes);
        }
        i++;
    }

    if (st_cfg->rate != out->proxy_config.rate) {
        size_t resample_bytes = 0;
        const void *resample_buf = NULL;

        resample_bytes = usb_data_resample_process(out,
            wr_buf, bytes, &resample_buf);
        if (resample_bytes < 0) {
            AM_LOGE("resample_bytes=%zu", resample_bytes);
            return 0;
        }
        wr_buf = resample_buf;
        bytes = resample_bytes;
        st_cfg->rate = out->proxy_config.rate;
    }
    if (memcmp(st_cfg, &out->proxy_config, sizeof(*st_cfg)) != 0) {
        char s0[PCM_CONFIG_STR_LEN], s1[PCM_CONFIG_STR_LEN];
        AM_LOGE("tag=usb assert: after convert, st_cfg should equal to proxy config hal=%s pxy=%s",
                show_pcm_config(st_cfg, s0, PCM_CONFIG_STR_LEN),
                show_pcm_config(&out->proxy_config, s1, PCM_CONFIG_STR_LEN));
        return bytes;
    }
    ret = proxy_write(&out->proxy, wr_buf, bytes);
    if (ret != 0) {
        AM_LOGE("fail to write to proxy");
    }
    if (get_debug_value(AML_DUMP_AUDIOHAL_USB)) {
        aml_dump_audio_bitstreams("/data/audio/usb_final.raw", wr_buf, bytes);
    }
    return bytes;
}

char *usb_out_get_parameters(struct usb_out *out, const char *keys)
{
    ALOGV("++usb_out_get_parameters() keys:%s", keys);
    char *params_str = NULL;
    if (out) {
        params_str =  device_get_parameters(&out->profile, keys);
    } else {
        params_str = strdup("");
        AM_LOGW("out:%p", out);
    }
    ALOGV("--usb_out_get_parameters() params_str:%s", params_str);
    return params_str;
}

int usb_out_set_parameters(struct audio_stream *stream __unused, const char *kvpairs)
{
    ALOGV("usb_out_set_parameters() keys:%s", kvpairs);

    // The set parameters here only matters when the routing devices are changed.
    // When the device version is not less than 3.0, the framework will use create
    // audio patch API instead of set parameters to change audio routing.
    return 0;
}

