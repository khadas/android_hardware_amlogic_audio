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

#define LOG_TAG "audio_hw_hal_resourcemgr"

#include <stdio.h>
#include <sys/types.h>
#include <pthread.h>
#include <cutils/log.h>
#include <cutils/properties.h>
#include <system/audio.h>
#include <audio_route/audio_route.h>

#include "audio_hw_resource_mgr.h"
#include "audio_hw_resource_def.h"
#include "aml_alsa_mixer.h"
#include "audio_hw_utils.h"
#include "audio_hw.h"
#include "aml_audio_stream.h"
#include "alsa_device_parser.h"
#include "aml_audio_command_worker.h"
#include "audio_usb_hal.h"
#include "audio_bt_hal.h"

#define MIXER_XML_PATH "/vendor/etc/mixer_paths.xml"
//#define DEBUG_DUMP_PORT_INFO 1

enum chip_type_e {
    CHIP_ID_T5 = 0,
    CHIP_ID_T5D,
};

//confirm platform type when adev_open
struct platform_type {
    bool is_TV;
    bool is_TABLET;
    bool is_BDS;
    bool is_SBR;
    bool is_STB;
};

typedef struct port_info_map {
    //KEY: IN_PORT or OUT_PORT
    int port;

    //VALUE
    audio_devices_t device;
    float gain;
    bool mute;
    bool fade_mute;
    //whether device connected or routed
    bool enable;
    //routed or connected count
    int count;
} port_info_map;

typedef struct audio_hw_resource_mgr
{
    struct aml_audio_device *adev;
    struct audio_route *ar;
    //ALSA mixer ctrl handle
    struct aml_mixer_handle *mixer_ctrl;
    struct platform_type platform_types;
    //TODO:
    enum chip_type_e chip_type;

    /*user may update device to primary audio HAL,
      but not do routing, such as BT,A2DP or multi-output.
      x_avail_devices: available devices for Audio primary
      x_routed_devices: devices routed by Audio primary
      x_devices_map: record all devices add or routing count and other info
    */
    //input devices routing description
    audio_devices_t in_avail_devices;
    audio_devices_t in_routed_devices;
    enum IN_PORT active_inport;
    port_info_map in_devices_map[INPORT_MAX];
    //input devices routing description
    audio_devices_t out_avail_devices;
    audio_devices_t out_routed_devices;
    enum OUT_PORT active_outport;
    port_info_map out_devices_map[OUTPORT_MAX];
    //hdmi connected flags
    bool bHDMIARCon;
    bool bHDMIEARCon;
    bool bHDMIConnected;
    bool bHDMIConnected_update;
    //do force routing ignore already routed count
    bool force_routing;
    pthread_mutex_t lock;
} audio_hw_resource_mgr;

struct audio_hw_resource_mgr *get_hw_resource_manager(struct aml_audio_device *adev);

static inline struct port_info_map * get_in_port_info_map(struct audio_hw_resource_mgr *mgr, int port_id)
{
    if (port_id > INPORT_MAX) {
        return NULL;
    }
    return &mgr->in_devices_map[port_id];
}

static inline struct port_info_map * get_out_port_info_map(struct audio_hw_resource_mgr *mgr, int port_id)
{
    if (port_id > OUTPORT_MAX) {
        return NULL;
    }
    return &mgr->out_devices_map[port_id];
}

static inline void set_port_enable(struct port_info_map *port_info, audio_devices_t device, bool enable)
{
    if (enable) {
        port_info->device |= device;
        port_info->count++;
        port_info->enable = true;
    } else {
        port_info->count--;
        if (port_info->count == 0) {
            port_info->enable = false;
            port_info->device &= ~device;
        }
    }
}

static inline bool is_port_enable(struct port_info_map *port_info)
{
    return port_info->enable;
}

static inline void dump_port_info(struct port_info_map *port)
{
    AM_LOGI("--- Dump device port info ---");
    AM_LOGI("\tport:%s device:0x%x enable:%d count:%d gain:%.4f",
        outputPort2Str(port->port), port->device, port->enable, port->count, port->gain);
}

static inline int get_device_enable_count(struct audio_hw_resource_mgr *mgr, audio_devices_t device)
{
    int dev_port;
    int ret = android_dev_convert_to_hal_dev(device, &dev_port);
    if (ret < 0 || (device == AUDIO_DEVICE_NONE)) {
        AM_LOGE("Warning! Not support android input device:0x%x routing!", device);
        return 0;
    }

    struct port_info_map * port_info = get_in_port_info_map(mgr, dev_port);
    return port_info->count;
}

static inline void update_routed_device_l(struct audio_hw_resource_mgr *mgr, audio_devices_t device, bool enable)
{
    int dev_port;
    int ret = android_dev_convert_to_hal_dev(device, &dev_port);
    if (ret < 0 || (device == AUDIO_DEVICE_NONE)) {
        AM_LOGE("Warning! Not support android input device:0x%x routing!", device);
        return;
    }

    struct port_info_map * port_info = get_in_port_info_map(mgr, dev_port);
    if (enable)
    {
        set_port_enable(port_info, device, enable);

        if (audio_is_input_device(device)) {
            mgr->in_routed_devices |= device;
            mgr->in_avail_devices |= device;
        } else if (audio_is_output_device(device)) {
            mgr->out_routed_devices |= device;
            mgr->out_avail_devices |= device;
        }
    }
    else
    {
        set_port_enable(port_info, device, enable);

        if (audio_is_input_device(device)) {
            mgr->in_routed_devices &= ~device;
            if (!is_port_enable(port_info)) {
                mgr->in_avail_devices &= ~device;
            }
        } else if (audio_is_output_device(device)) {
            mgr->out_routed_devices &= ~device;
            if (!is_port_enable(port_info)) {
                mgr->out_avail_devices &= ~device;
            }
        }
    }
}

static inline void update_avail_device_l(struct audio_hw_resource_mgr *mgr, audio_devices_t device, bool enable)
{
    int dev_port;
    int ret = android_dev_convert_to_hal_dev(device, &dev_port);
    if (ret < 0 || (device == AUDIO_DEVICE_NONE)) {
        AM_LOGE("Warning! Not support android input device:0x%x routing!", device);
        return;
    }

    struct port_info_map * port_info = get_in_port_info_map(mgr, dev_port);
    if (enable) {
        set_port_enable(port_info, device, enable);

        if (audio_is_input_device(device)) {
            mgr->in_avail_devices |= device;
        } else if (audio_is_output_device(device)) {
            mgr->out_avail_devices |= device;
        }
    } else {
        set_port_enable(port_info, device, enable);

        if (audio_is_input_device(device)) {
            if (!is_port_enable(port_info)) {
                mgr->in_avail_devices &= ~device;
            }
        } else if (audio_is_output_device(device)) {
            if (!is_port_enable(port_info)) {
                mgr->out_avail_devices &= ~device;
            }
        }
    }
}

enum IN_PORT get_active_inport(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    return mgr->active_inport;
}

audio_devices_t get_avail_in_devices(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    return mgr->in_avail_devices;
}

audio_devices_t get_avail_out_devices(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    return mgr->out_avail_devices;
}


void set_inport_gain(struct aml_audio_device *adev, enum IN_PORT port, float gain)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    struct port_info_map * port_info = get_in_port_info_map(mgr, port);
    if (!port_info) {
        AM_LOGW("Waring,  port_info = NULL for in_port:%d", port);
        return;
    }
    port_info->gain = gain;
    AM_LOGI("port:%s gain:%0.4f",  inputPort2Str(port), port_info->gain);
}

float get_inport_gain(struct aml_audio_device *adev, enum IN_PORT port)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    struct port_info_map * port_info = get_in_port_info_map(mgr, port);
    if (!port_info) {
        AM_LOGW("Waring, port_info = NULL for in_port:%d return 0.0", port);
        return 0.0;
    }
    AM_LOGI("port:%s gain:%0.4f", inputPort2Str(port), port_info->gain);
    return port_info->gain;
}

float get_active_inport_gain(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    enum IN_PORT port = mgr->active_inport;
    if (port == INPORT_NULL) {
        AM_LOGW("Waring! active_inport = NULL return 0.0");
        return 0.0;
    }

    struct port_info_map * port_info = get_in_port_info_map(mgr, port);
    if (!port_info) {
        AM_LOGW("Waring, port_info = NULL for in_port:%d return 0.0", port);
        return 0.0;
    }
    AM_LOGI("port:%s gain:%0.4f", inputPort2Str(port), port_info->gain);
    return port_info->gain;
}

int set_input_device_avail(struct aml_audio_device *adev, audio_devices_t in_device, bool enable)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    int inport;
    int ret = android_dev_convert_to_hal_dev(in_device, &inport);
    if (ret < 0) {
        AM_LOGE("Warning! Not support android input device:0x%x routing!",  in_device);
        return -EINVAL;
    }

    pthread_mutex_lock(&mgr->lock);

    mgr->active_inport = inport;
    update_avail_device_l(mgr, in_device, enable);

    pthread_mutex_unlock(&mgr->lock);
    AM_LOGD("device:0x%x avail_in_devices:%x routed_in_device:0x%x",
           in_device, mgr->in_avail_devices, mgr->in_routed_devices);
    return 0;
}

int set_output_device_avail(struct aml_audio_device *adev, audio_devices_t device, bool enable)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    int inport;
    bool is_earc_connected = false;
    int ret = android_dev_convert_to_hal_dev(device, &inport);
    if (ret < 0) {
        AM_LOGE("Warning! Not support android input device:0x%x routing!", device);
        return -EINVAL;
    }

    pthread_mutex_lock(&mgr->lock);
    update_avail_device_l(mgr, device, enable);

    if (device & AUDIO_DEVICE_OUT_HDMI_ARC) {
        mgr->bHDMIConnected = enable;
        mgr->bHDMIARCon = enable;
        mgr->bHDMIConnected_update = true;

        /*
         * AUDIO DEVICE OUT HDMI EARC is multi-bit mask, for convenience
         * it is treated as ARC(single-bit mask) in audiohal device connect logic.
        */
        is_earc_connected = (ATTEND_TYPE_EARC == aml_audio_earctx_get_type(adev));
        if (enable && is_earc_connected) {
            mgr->bHDMIEARCon = true;
        } else {
            mgr->bHDMIEARCon = false;
        }
        AM_LOGD("hdmi_arc enable %d, is_earc 0x%x, bHDMIEARCon %d",
            enable, is_earc_connected, mgr->bHDMIEARCon);
    } else if (device == AUDIO_DEVICE_OUT_HDMI) {
        mgr->bHDMIConnected = enable;
        mgr->bHDMIConnected_update = true;
    }

    pthread_mutex_unlock(&mgr->lock);

    AM_LOGD("device:0x%x avail_out_devices:%x routed_out_devices:0x%x",
           device, mgr->out_avail_devices, mgr->out_routed_devices);
    return 0;
}

bool is_HDMI_connected(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    return (mgr->bHDMIConnected ? true : false);
}

bool is_HDMI_reconnected(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    return mgr->bHDMIConnected_update;
}

void set_HDMI_reconnected_flag(struct aml_audio_device *adev, bool enable)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    mgr->bHDMIConnected_update = enable;
}

bool is_arc_connected(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    return mgr->bHDMIARCon;
}

bool is_earc_connected(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    return mgr->bHDMIEARCon;
}

int do_drc_device_switch(struct aml_audio_device *adev, audio_devices_t out_device)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    int ret = 0;
    unsigned int master_vol = 0;
    int drc_src = 0;
    bool is_headphone = false;
    bool is_attr_valid = false;

    if (!adev || !mgr) {
        AM_LOGW("invalid input pointer, adev = %p mgr = %p\n", adev, mgr);
        return -EINVAL;
    }

    is_attr_valid = (adev->eq_data.aml_attr != NULL) &&
                    (adev->eq_data.aml_attr->fdrc.fdrc_headphone_table != NULL) &&
                    (adev->eq_data.aml_attr->fdrc.fdrc_headphone_table->reg_cnt != 0);
    if (!is_attr_valid) {
        AM_LOGW("aml_attr/fdrc_table is NULL or reg_cnt = 0, skip drc/eq set\n");
        goto routing_done;
    }

    switch (out_device) {
        case AUDIO_DEVICE_OUT_WIRED_HEADPHONE:
            is_headphone = true;
            drc_src = AML_EQDRC_SRC_HEADPHONE;
            master_vol = AML_DRC_HEADPHONE_VOLUME;
            break;
        case AUDIO_DEVICE_OUT_SPEAKER:
            drc_src = AML_EQDRC_SRC_SPEAKER;
            master_vol = adev->eq_data.aml_attr->volume.master;
            break;
        default:
            AM_LOGW("Warning! un-support device:0x%x", out_device);
            ret = -EINVAL;
            goto routing_done;
    }

    aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_AED_CLIP_THD, 0);
    ret = eq_drc_ctl_value_set(0, false, "AED Full-band DRC enable");
    if (ret < 0) {
        AM_LOGW("eq_drc_ctl_value_set close DRC fail, ret = %d\n", ret);
        goto routing_done;
    }
    fdrc_set_table(&adev->eq_data, drc_src);
    aml_mixer_ctrl_set_int(mgr->mixer_ctrl, AML_MIXER_ID_AED_MASTER_VOLUME, master_vol);

    if (is_headphone) {
        ret = eq_drc_ctl_value_set(0, true, "AED Full-band DRC enable");
        if (ret < 0) {
            AM_LOGW("eq_drc_ctl_value_set open DRC fail, ret = %d\n", ret);
            goto routing_done;
        }
    } else {
        bool eq_enable = (adev->eq_data.aml_attr->eq.enable) && (adev->eq_data.eq_enable_setting);
        char *eq_enable_name = adev->eq_data.aml_attr->eq.eq_enable_name;
        if (eq_enable_name == NULL) {
            AM_LOGW("eq_enable_name is NULL, skip eq set\n");
            ret = -EINVAL;
            goto routing_done;
        }
        ret = eq_drc_ctl_value_set(0, (int)eq_enable, eq_enable_name);
        if (ret < 0) {
            AM_LOGW("eq parm set fail, ret = %d\n", ret);
            goto routing_done;
        }

        char *fdrc_enable_name = adev->eq_data.aml_attr->fdrc.fdrc_enable_name;
        if (fdrc_enable_name == NULL) {
            AM_LOGW("fdrc_enable_name is NULL, skip fdrc set\n");
            ret = -EINVAL;
            goto routing_done;
        }
        ret = eq_drc_ctl_value_set(0, (int)adev->eq_data.aml_attr->fdrc.enable, fdrc_enable_name);
        if (ret < 0) {
            AM_LOGW("fdrc parm set fail, ret = %d\n", ret);
            goto routing_done;
        }
    }
    aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_AED_CLIP_THD, 0x7fffff);
routing_done:
    return ret;
}

//which source DMA is selected for input port
int set_audio_source_routing(struct aml_audio_device *adev, enum input_source audio_source)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    int ret = 0;
    bool is_auge = alsa_device_is_auge();
    int src = audio_source;
    if (is_auge)
    {
        switch (audio_source)
        {
        case LINEIN:
            src = TDMIN_A;
            break;
        case ATV:
            src = FRATV;
            break;
        case HDMIIN:
            src = FRHDMIRX;
            break;
        case ARCIN:
            src = EARCRX_DMAC;
            break;
        case SPDIFIN:
            src = SPDIFIN_AUGE;
            break;
        default:
            AM_LOGW("src: %d not support",  src);
            src = FRHDMIRX;
            break;
        }
    }

    pthread_mutex_lock(&mgr->lock);
    ret = aml_mixer_ctrl_set_int(mgr->mixer_ctrl, AML_MIXER_ID_AUDIO_IN_SRC, src);
    pthread_mutex_unlock(&mgr->lock);

    return ret;
}

void enable_device_force_routing(struct aml_audio_device *adev, bool enable)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    pthread_mutex_lock(&mgr->lock);
    mgr->force_routing = enable;
    pthread_mutex_unlock(&mgr->lock);
}

int do_input_device_routing(struct aml_audio_device *adev, audio_devices_t in_device, bool enable)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    struct port_info_map *port_info = NULL;
    int inport;
    int ret = android_dev_convert_to_hal_dev(in_device, &inport);
    if (ret < 0 || (in_device == AUDIO_DEVICE_NONE)) {
        AM_LOGE("Warning! [%s] un-support device:0x%x do nothing!", (enable? "ADD" : "RM"), in_device);
        return -EINVAL;
    }

    port_info = get_in_port_info_map(mgr, inport);
    if (!port_info) {
        AM_LOGE("Warning! [%s] get port_info fail! device:0x%x",(enable? "ADD" : "RM"), in_device);
        return -EINVAL;
    }

    pthread_mutex_lock(&mgr->lock);

    bool is_routed = ~AUDIO_DEVICE_BIT_IN & in_device & mgr->in_routed_devices;
    if (enable && is_routed) {
        AM_LOGD("Warning! [%s] already routed device:0x%x, do nothing!",(enable? "ADD" : "RM"), in_device);
        //goto routing_done;
    }

    if (!enable && !is_routed) {
        AM_LOGD("Warning! [%s] not routed device:0x%x, do nothing!",(enable? "ADD" : "RM"), in_device);
        goto routing_done;
    }

    switch (in_device)
    {
    case AUDIO_DEVICE_IN_BUILTIN_MIC:
    case AUDIO_DEVICE_IN_BACK_MIC:
        if (enable) {
            audio_route_apply_path(mgr->ar, "main_mic");
            //TODO:if do device routing then update it as active port
        } // Note: input device no un-routing mixer ctrl
        break;
    case AUDIO_DEVICE_IN_WIRED_HEADSET:
        if (enable) {
            audio_route_apply_path(mgr->ar, "headset-mic");
        }
        break;
    case AUDIO_DEVICE_IN_HDMI:
        if (enable) {
            audio_route_apply_path(mgr->ar, "hdmirx_in");
        }
        break;
    case AUDIO_DEVICE_IN_LINE:
        if (enable) {
            audio_route_apply_path(mgr->ar, "line_in");
        }
        break;
    case AUDIO_DEVICE_IN_TV_TUNER:
        if (enable) {
            audio_route_apply_path(mgr->ar, "atv_in");
        }
        break;
    default:
        AM_LOGW("Warning! un-support device:0x%x", in_device);
        ret = -EINVAL;
        break;
    }

    if (ret == 0) {
        update_routed_device_l(mgr, in_device, enable);
        audio_route_update_mixer(mgr->ar);
    }

#ifdef DEBUG_DUMP_PORT_INFO
    dump_port_info(port_info);
#endif
    AM_LOGD("[%s] device:0x%x avail_in_devices:%x routed_in_device:0x%x", (enable? "ADD" : "RM"),
           in_device, mgr->in_avail_devices, mgr->in_routed_devices);

routing_done:
    pthread_mutex_unlock(&mgr->lock);
    return ret;
}

int do_output_device_routing(struct aml_audio_device *adev, audio_devices_t out_device, bool enable)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    int outport;
    int ret = android_dev_convert_to_hal_dev(out_device, &outport);
    if (ret < 0 || (out_device == AUDIO_DEVICE_NONE)) {
        AM_LOGE("Warning! [%s] un-support device:0x%x routing!", (enable? "ADD" : "RM"), out_device);
        return -EINVAL;
    }

    struct port_info_map *port_info = get_out_port_info_map(mgr, outport);
    if (!port_info) {
        AM_LOGE("Warning! [%s] get port_info fail! device:0x%x", (enable? "ADD" : "RM"), out_device);
        return -EINVAL;
    }

    pthread_mutex_lock(&mgr->lock);

    if (!mgr->force_routing) {
        bool is_routed = out_device & mgr->out_routed_devices;
        if (enable && is_routed) {
            AM_LOGD("Warning! [%s] already routed device:0x%x do nothing!", (enable? "ADD" : "RM"), out_device);
            goto routing_done;
        }

        if (!enable && !is_routed) {
            AM_LOGW("Warning! [%s] not routed device:0x%x  do nothing!",  (enable? "ADD" : "RM"), out_device);
            goto routing_done;
        }
    }

    switch (out_device)
    {
    // case AUDIO_DEVICE_OUT_HDMI:
    case AUDIO_DEVICE_OUT_AUX_DIGITAL:
        if (enable) {
            audio_route_apply_path(mgr->ar, "hdmi");
            /*when unmute hdmi, need reset alsa raw output*/
            adev->reset_hdmitx_audio = true;
        } else {
            audio_route_apply_path(mgr->ar, "hdmi_off");
        }
        break;
    case AUDIO_DEVICE_OUT_WIRED_HEADSET:
    case AUDIO_DEVICE_OUT_WIRED_HEADPHONE:
        if (enable) {
            audio_route_apply_path(mgr->ar, "headphone");
            if (!adev->headphone_aq_init) {
                do_drc_device_switch(adev, AUDIO_DEVICE_OUT_WIRED_HEADPHONE);
                adev->headphone_aq_init = true;
                adev->speaker_aq_init = false;
            }
        } else{
            audio_route_apply_path(mgr->ar, "headphone_off");
        }
        break;
    case AUDIO_DEVICE_OUT_BUS:
    case AUDIO_DEVICE_OUT_SPEAKER:
    case AUDIO_DEVICE_OUT_EARPIECE:
        if (enable) {
            audio_route_apply_path(mgr->ar, "speaker");
            if (!adev->speaker_aq_init) {
                do_drc_device_switch(adev, AUDIO_DEVICE_OUT_SPEAKER);
                adev->speaker_aq_init = true;
                adev->headphone_aq_init = false;
            }
        } else {
            audio_route_apply_path(mgr->ar, "speaker_off");
        }
        break;
    case AUDIO_DEVICE_OUT_SPDIF:
        if (enable) {
            audio_route_apply_path(mgr->ar, "spdif_on");
        } else {
            audio_route_apply_path(mgr->ar, "spdif_off");
        }
        break;
    case AUDIO_DEVICE_OUT_HDMI_ARC:
        {
            int extern_arc = 0;
            if (check_chip_name("t5", 3, mgr->mixer_ctrl) || check_chip_name("t5d", 3, mgr->mixer_ctrl)) {
                extern_arc = 1;
            }

            if (enable) {
                aml_audio_command_delay_unmute(adev->aml_command_worker, AUDIO_DEVICE_OUT_HDMI_ARC, 1400 /*ms*/);
            } else {
                /*FIXME: this code should improve with audio_route_apply_path later*/
                if (extern_arc) {
                    aml_mixer_ctrl_set_int(mgr->mixer_ctrl, AML_MIXER_ID_SPDIF_MUTE, !enable);
                } else {
                    if (is_earc_descrpt())
                        aml_mixer_ctrl_set_int(mgr->mixer_ctrl, AML_MIXER_ID_ARC_EARC_SPDIFOUT_REG_MUTE, !enable);
                    else {
                        /*txhd2 use mixer_paths.xml,forward compatbility*/
                        if (!check_chip_name("txhd2", 3, mgr->mixer_ctrl))
                            aml_mixer_ctrl_set_int(mgr->mixer_ctrl, AML_MIXER_ID_HDMI_ARC_AUDIO_ENABLE, enable);
                    }
                }

                audio_route_apply_path(mgr->ar, "hdmi_arc_off");
            }
        }
        break;
    default:
        AM_LOGW("Warning! un-support device:0x%x", out_device);
        ret = -EINVAL;
        break;
    }

    if (ret == 0) {
        if (!mgr->force_routing) {
            update_routed_device_l(mgr, out_device, enable);
        }
        audio_route_update_mixer(mgr->ar);
    }

#ifdef DEBUG_DUMP_PORT_INFO
    dump_port_info(port_info);
#endif
    AM_LOGD("[%s] device:0x%x avail_out_devices:%x routed_out_device:0x%x is_force:%d", (enable? "ADD" : "RM"),
           out_device, mgr->out_avail_devices, mgr->out_routed_devices, mgr->force_routing);

routing_done:
    pthread_mutex_unlock(&mgr->lock);
    return ret;
}

int set_output_device_mute(struct aml_audio_device *adev, audio_devices_t device, bool enable, bool use_fade)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    int outport;
    int ret = android_dev_convert_to_hal_dev(device, &outport);
    if (ret < 0 || (device == AUDIO_DEVICE_NONE)) {
        AM_LOGE("Warning! [%s] un-support device:0x%x", (enable? "mute" : "un-mute"), device);
        return -EINVAL;
    }

    struct port_info_map* port_info = get_out_port_info_map(mgr, outport);
    if (!port_info) {
        AM_LOGE("Warning! [%s] get port_info fail! device:0x%x", (enable? "mute" : "un-mute"), device);
        return -EINVAL;
    }

    int extern_arc = 0;
    if (check_chip_name("t5", 3, mgr->mixer_ctrl) || check_chip_name("t5d", 3, mgr->mixer_ctrl)) {
        extern_arc = 1;
    }

    pthread_mutex_lock(&mgr->lock);

    switch ((int)device)
    {
    case AUDIO_DEVICE_OUT_SPDIF:
        if (extern_arc) {
            aml_mixer_ctrl_set_int(mgr->mixer_ctrl, AML_MIXER_ID_SPDIF_B_MUTE, enable);
        } else{
            if (enable) {
                audio_route_apply_path(mgr->ar, "spdif_off");
            } else {
                audio_route_apply_path(mgr->ar, "spdif_on");
            }
            audio_route_update_mixer(mgr->ar);
        }

        port_info->mute = enable;
        break;
    case AUDIO_DEVICE_OUT_HDMI_ARC:
        /*FIXME: this code should improve with audio_route_apply_path later*/
        if (extern_arc) {
            aml_mixer_ctrl_set_int(mgr->mixer_ctrl, AML_MIXER_ID_SPDIF_MUTE, enable);
        } else {
            if (is_earc_descrpt())
                aml_mixer_ctrl_set_int(mgr->mixer_ctrl, AML_MIXER_ID_ARC_EARC_SPDIFOUT_REG_MUTE, enable);
            else {
                /*txhd2 use mixer_paths.xml,forward compatbility*/
                if (!check_chip_name("txhd2", 3, mgr->mixer_ctrl))
                    aml_mixer_ctrl_set_int(mgr->mixer_ctrl, AML_MIXER_ID_HDMI_ARC_AUDIO_ENABLE, !enable);
            }
        }
        /*hdmi_arc mute from mixer_paths.xml*/
        if (enable) {
            /*hdmi arc off is mute kcontrol, not enable*/
            audio_route_apply_path(mgr->ar, "hdmi_arc_off");
        } else {
            audio_route_apply_path(mgr->ar, "hdmi_arc");
        }
        audio_route_update_mixer(mgr->ar);

        port_info->mute = enable;
        break;
    case AUDIO_DEVICE_OUT_SPEAKER:
        if (!use_fade) { //mute/un-mute speaker by routing
            if (enable) {
                audio_route_apply_path(mgr->ar, "speaker_off");
            } else {
                audio_route_apply_path(mgr->ar, "speaker");
            }
            audio_route_update_mixer(mgr->ar);
        } else { //mute/un-mute speaker by fade HW
            if (enable) {
                // Need reset fading status, keep alsa mixer and audio route same status.
                audio_route_apply_path(mgr->ar, "speaker_fadein");
                audio_route_update_mixer(mgr->ar);
                audio_route_apply_path(mgr->ar, "speaker_fadeout");
            } else {
                audio_route_apply_path(mgr->ar, "speaker_fadein");
            }
            audio_route_update_mixer(mgr->ar);
            port_info->fade_mute = enable;
        }
        port_info->mute = enable;
        break;
    case AML_AUDIO_DEVICE_OUT_EXTERNAL_SPEAKER:
        if (enable) {
            audio_route_apply_path(mgr->ar, "amp_power_off");
        } else {
            audio_route_apply_path(mgr->ar, "amp_power");
        }
        audio_route_update_mixer(mgr->ar);
        break;
    case AUDIO_DEVICE_OUT_WIRED_HEADSET:
    case AUDIO_DEVICE_OUT_WIRED_HEADPHONE:
        if (!use_fade) { //mute/un-mute speaker by routing
            if (enable) {
                audio_route_apply_path(mgr->ar, "headphone_off");
            } else {
                audio_route_apply_path(mgr->ar, "headphone");
            }
            audio_route_update_mixer(mgr->ar);
        } else { //mute/un-mute speaker by fade HW
            if (enable) {
                // Need reset fading status, keep alsa mixer and audio route same status.
                audio_route_apply_path(mgr->ar, "headphone_fadein");
                audio_route_update_mixer(mgr->ar);
                audio_route_apply_path(mgr->ar, "headphone_fadeout");
            } else {
                audio_route_apply_path(mgr->ar, "headphone_fadein");
            }
            audio_route_update_mixer(mgr->ar);
            port_info->fade_mute = enable;
        }
        port_info->mute = enable;
        break;
    case AUDIO_DEVICE_OUT_USB_HEADSET:
    case AUDIO_DEVICE_OUT_USB_DEVICE:
        if (adev->usb) {
            adev->usb->mute_flag = enable;
        }
        break;
    case AUDIO_DEVICE_OUT_BLUETOOTH_A2DP:
    case AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_HEADPHONES:
    case AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_SPEAKER:
    case AUDIO_DEVICE_OUT_BLE_HEADSET:
    case AUDIO_DEVICE_OUT_BLE_SPEAKER:
    case AUDIO_DEVICE_OUT_BLE_BROADCAST:
        if (enable) {
            aml_bluetooth_audio_set_mute(true);
        } else {
            aml_bluetooth_audio_set_mute(false);
        }
        break;
    default:
        ret = -EINVAL;
        AM_LOGW("Warning, un-support device:0x%x", device);
        break;
    }

    pthread_mutex_unlock(&mgr->lock);
    AM_LOGI("device:0x%x mute:%d port_mute:%d using_fade:%d", device, enable, port_info->mute, use_fade);
    return ret;
}

int set_output_aed_mute(struct aml_audio_device *adev, audio_devices_t device, bool enable, bool use_fade)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    if (device == AUDIO_DEVICE_NONE) {
        AM_LOGE("Warning! [%s] un-support device:0x%x", (enable? "mute" : "un-mute"), device);
        return -EINVAL;
    }

    int master_vol = 0;
    int ret = 0;
    pthread_mutex_lock(&mgr->lock);
    ret = aml_get_aed_default_master_volume((struct audio_hw_device *)adev, &master_vol);
    if (ret == -1) {
        AM_LOGW(" get aed volume is null");
        pthread_mutex_unlock(&mgr->lock);
        return ret;
    }

    if (enable) {
        aml_set_aed_master_volume((struct audio_hw_device *)adev, 0);
    } else {
        aml_set_aed_master_volume((struct audio_hw_device *)adev, master_vol);
    }
    pthread_mutex_unlock(&mgr->lock);
    AM_LOGI("device:0x%x mute:%d using_fade:%d", device, enable, use_fade);
    return 0;
}

void set_tdmout_mute(struct aml_audio_device *adev, bool mute)
{
    if (mute)
        aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_TDMOUT_B_MUTE, 1);
    else
        aml_mixer_ctrl_set_int(&adev->alsa_mixer, AML_MIXER_ID_TDMOUT_B_MUTE, 0);

    AM_LOGI("tdmb is set mute:%d", mute);
}

//reset acodec dac
int aml_audio_reset_acodec_dac(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    int ret = -1;
    //do dac reset for workaround current noise.  OTT-88116
    ret = aml_mixer_ctrl_set_int(mgr->mixer_ctrl, AML_MIXER_ID_DAC_DACLR_RESET, true);
    AM_LOGI(" reset acodec DACLR element");
    return ret;
}

bool is_output_device_muted(struct aml_audio_device *adev,
        audio_devices_t device, bool fade_mute)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    struct port_info_map* port_info = NULL;
    int outport = 0, extern_arc = 0, ret = 0;
    bool muted = false;

    ret = android_dev_convert_to_hal_dev(device, &outport);
    if (ret < 0 || (device == AUDIO_DEVICE_NONE)) {
        AM_LOGE("Warning! un-support device:%#x", device);
        return false;
    }

    port_info = get_out_port_info_map(mgr, outport);
    AM_LOGV("device:%#x port_mute:%d, fade_mute:%d",
        device, port_info->mute, port_info->fade_mute);

    if (fade_mute)
        muted = port_info->fade_mute;
    else
        muted = port_info->mute;

    return muted;
}

struct audio_hw_resource_mgr *get_hw_resource_manager(struct aml_audio_device *adev)
{
    if (adev->hw_resource_mgr == NULL)
    {
        audio_hw_resource_mgr *mgr = aml_audio_calloc(1, sizeof(struct audio_hw_resource_mgr));
        adev->hw_resource_mgr = mgr;
    }
    return adev->hw_resource_mgr;
}


bool is_TV(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    return mgr->platform_types.is_TV;
}

bool is_TABLET(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    return mgr->platform_types.is_TABLET;
}

bool is_BDS(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    return mgr->platform_types.is_BDS;
}

bool is_SBR(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    return mgr->platform_types.is_SBR;
}

bool is_STB(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    return mgr->platform_types.is_STB;
}

bool is_SBR_active(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    if (mgr->platform_types.is_SBR && adev->enable_soundbar_mode) {
        return true;
    }
    return false;
}

bool is_PureOTT_active(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    if (mgr->platform_types.is_SBR && !adev->enable_soundbar_mode) {
        return true;
    }
    return false;
}


void confirm_platform_type(audio_hw_resource_mgr *mgr)
{
#if defined(TV_AUDIO_OUTPUT)
    mgr->platform_types.is_TV = true;
    /* by default, BDS will share the same audio feature as TV */
    /*Currently BDS has same logic control and audio pipeline with TV, not use this is_BDS variable.
    **BDS = TV + HDMI tx, HDMI tx only be used to transmit pcm data that same with tdm speaker.
    */
    mgr->platform_types.is_BDS = /*check_chip_name("t7", 2, &adev->alsa_mixer) ? true : */false;
    /*Now SoundBar type is depending on TV audio as only tv support multi-channel LPCM output*/
    mgr->platform_types.is_SBR = aml_audio_check_sbr_product();
    mgr->platform_types.is_TABLET = property_get_bool("ro.vendor.platform.is.tablet", false);
    AM_LOGI("TV platform,soundbar platform %d tablet platform %d", mgr->platform_types.is_SBR, mgr->platform_types.is_TABLET);
#else
    mgr->platform_types.is_STB = true;//property_get_bool("ro.vendor.platform.is.stb", false);
    mgr->platform_types.is_SBR = aml_audio_check_sbr_product();
    mgr->platform_types.is_STB = !mgr->platform_types.is_SBR;
    AM_LOGI("OTT platform(%d) Soundbar platform %d", mgr->platform_types.is_STB, mgr->platform_types.is_SBR);
#endif
}

/*TODO
int confirm_chip_type(audio_hw_resource_mgr *mgr)
{

}
*/

int init_audio_hw_resource_mgr(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    int retry_count = 0;
    int ret = 0;

    if (!mgr) {
        AM_LOGE("Error, hw_source_mgr = NULL!");
        ret = -EINVAL;
        goto err;
    }

    mgr->adev = adev;
    mgr->ar = audio_route_init(adev->card, MIXER_XML_PATH);
    /* some external codec init time last longer, wait 1s before timeout */
    while (mgr->ar == NULL)
    {
        usleep(20 * 1000); // 20MS
        mgr->ar = audio_route_init(adev->card, MIXER_XML_PATH);
        retry_count++;
        if (retry_count > 50)
            break;
    }

    if (mgr->ar == NULL) {
        AM_LOGE("audio route init failed");
        ret = -EINVAL;
        goto err;
    }

    ret = open_mixer_handle(&adev->alsa_mixer);
    if (ret < 0) {
        AM_LOGE("Error, alsa mixer ctrl open failed, return!");
        goto err;
    }

    mgr->mixer_ctrl = &adev->alsa_mixer;
    mgr->active_inport = INPORT_NULL;
    mgr->active_outport = OUTPORT_NULL;

    pthread_mutex_init(&mgr->lock, NULL);

    audio_route_reset(mgr->ar);
    audio_route_update_mixer(mgr->ar);

    confirm_platform_type(mgr);
    AM_LOGI("OK");
    return ret;

err:
    destroy_hw_resource_mgr(adev);
    return ret;
}

void destroy_hw_resource_mgr(struct aml_audio_device *adev)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);
    if (!mgr) {
        AM_LOGE("Error, hw_source_mgr = NULL!");
        return;
    }

    if (mgr->ar) {
        audio_route_free(mgr->ar);
        mgr->ar = NULL;
    }
    close_mixer_handle(&adev->alsa_mixer);

    pthread_mutex_destroy(&mgr->lock);
    aml_audio_free(mgr);
    adev->hw_resource_mgr = NULL;
    AM_LOGI("done");
}

int aml_earctx_cs_mute(struct aml_audio_device *adev, bool mute)
{
    audio_hw_resource_mgr *mgr = get_hw_resource_manager(adev);

    return aml_mixer_ctrl_set_int(mgr->mixer_ctrl, AML_MIXER_ID_EARC_TX_CS_MUTE, mute);
}
