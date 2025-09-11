#define LOG_TAG "audio_hw_audioport_dvb"
//#define LOG_NDEBUG 0

#include <utils/Log.h>
#include <unistd.h>
#include <cutils/str_parms.h>
#include <AmlAudioOutPort.h>
#include <Aml_DVB_Audio.h>

using namespace android;

sp<AmlAudioOutPort> aml_audioport = new AmlAudioOutPort();
#if 0
int dvb_audio_start_decoder(int fmt, int has_video) {
   char temp_buf[64] = {0};
   int ret = aml_audioport->createAudioPatch();
   if (ret == NO_ERROR) {
      aml_audioport->setParameters(String8("hal_param_tuner_in=dtv"));
      sprintf (temp_buf, "hal_param_dtv_audio_fmt=%d", fmt);
      aml_audioport->setParameters(String8(temp_buf));
      memset(temp_buf,0,sizeof(temp_buf));
      sprintf (temp_buf, "hal_param_has_dtv_video=%d", has_video);
      aml_audioport->setParameters(String8(temp_buf));
      aml_audioport->setParameters(String8("hal_param_dtv_patch_cmd=1"));
   } else {
      ALOGI("createAudioPatch fail");
      return -1;
   }
   return NO_ERROR;
}

int dvb_audio_stop_decoder(void) {
   aml_audioport->setParameters(String8("hal_param_dtv_patch_cmd=2"));
   return aml_audioport->releaseAudioPatch();
}
#endif

int dvb_audio_pause_decoder(void) {
   return aml_audioport->setParameters(String8("hal_param_dtv_patch_cmd=3"));
}

int dvb_audio_resume_decoder(void) {

  return aml_audioport->setParameters(String8("hal_param_dtv_patch_cmd=4"));
}

int audio_hal_set_ad(int fmt, int pid) {
  ALOGI("fmt %d pid %d",fmt,pid);
  return NO_ERROR;
}

int dvb_audio_set_volume(float volume) {
    char temp_buf[64] = {0};
    sprintf (temp_buf, "SOURCE_GAIN=%f %f %f %f ", 1.0,volume,1.0,1.0);
    return aml_audioport->setParameters(String8("temp_buf"));

}

int dvb_audio_set_mute(int mute) {
   if (mute) {
       return aml_audioport->setParameters(String8("hal_param_tv_mute=1"));
   } else {
       return aml_audioport->setParameters(String8("hal_param_tv_mute=0"));
   }

}

int dvb_audio_set_pre_gain(int gain) {
    ALOGI("gain %d",gain);
    return NO_ERROR;
}

int dvb_audio_set_pre_mute(int mute) {
    if (mute ) {
       return aml_audioport->setParameters(String8("hal_param_tv_mute=1"));
    } else {
       return aml_audioport->setParameters(String8("hal_param_tv_mute=0"));
    }
}

int dvb_audio_get_latencyms(int demux_id) {
    ALOGV("demux_id %d",demux_id);
    struct str_parms *parms;
    int latencyms = 0;
    int ret = 0;
    char temp_buf[64] = {0};
    sprintf (temp_buf, "hal_param_dtv_dmx_id=%d", demux_id);
    aml_audioport->setParameters(String8(temp_buf));
    String8 mString = aml_audioport->getParameters(String8("hal_param_dtv_latencyms"));
    if (mString.size() != 0) {
        parms = str_parms_create_str(mString.c_str());
        ret = str_parms_get_int(parms, "hal_param_dtv_latencyms", &latencyms);
        if (ret < 0)
            ALOGE("str_parms_get_int is error ");
        str_parms_destroy (parms);
        mString.clear();
        ALOGI("dvb_latencyms:%d ", latencyms);
        return latencyms;
    } else {
         mString.clear();
         return -1;
    }
}

int dvb_audio_get_ac4_active_pres_id(int demux_id) {
    ALOGV("demux_id %d",demux_id);
    int ac4_active_pres_id = -1;
    int ret = 0;
    struct str_parms *parms;
    char temp_buf[64] = {0};
    sprintf (temp_buf, "hal_param_dtv_dmx_id=%d", demux_id);
    aml_audioport->setParameters(String8(temp_buf));
    String8 mString = aml_audioport->getParameters(String8("get_ac4_active_pres_id"));
    if (mString.size() != 0) {
        parms = str_parms_create_str(mString.c_str());
        ret = str_parms_get_int(parms, "ac4_active_pres_id", &ac4_active_pres_id);
        if (ret < 0)
            ALOGE("str_parms_get_int is error ");
        str_parms_destroy (parms);
        mString.clear();
        ALOGI("ac4_active_pres_id:%d ", ac4_active_pres_id);
        return ac4_active_pres_id;
    } else {
         mString.clear();
         return -1;
    }
}

int dvb_audio_set_sound_mode(int demux_id, int mode) {
    ALOGV("demux_id %d",demux_id);
    char temp_buf[64] = {0};
    sprintf (temp_buf, "hal_param_audio_output_mode=%d", mode);
    return aml_audioport->setParameters(String8(temp_buf));
}

int dvb_audio_get_sound_mode(int demux_id) {
    ALOGV("demux_id %d",demux_id);
    int dtv_sound_mode = 0;
    int ret = 0;
    struct str_parms *parms;
    String8 mString = aml_audioport->getParameters(String8("hal_param_audio_output_mode"));
    if (mString.size() != 0) {
       parms = str_parms_create_str(mString.c_str());
       ret = str_parms_get_int(parms, "hal_param_audio_output_mode", &dtv_sound_mode);
       if (ret < 0)
           ALOGE("str_parms_get_int is error ");
       str_parms_destroy (parms);
       mString.clear();
       ALOGI("dtv_sound_mode:%d ", dtv_sound_mode);
       return dtv_sound_mode;
    } else {
        mString.clear();
        return dtv_sound_mode;
    }

}

int dvb_audio_get_es_pts_dts_flag(int demux_id) {
    ALOGV("demux_id %d",demux_id);
    int ret = 0;
    char temp_buf[64] = {0};
    sprintf (temp_buf, "hal_param_dtv_dmx_id=%d", demux_id);
    aml_audioport->setParameters(String8(temp_buf));
    int dtv_es_pts_dts_flag = 0;
    struct str_parms *parms;
    String8 mString = aml_audioport->getParameters(String8("hal_param_dtv_es_pts_dts_flag"));
    if (mString.size() != 0) {
       parms = str_parms_create_str(mString.c_str());
       ret = str_parms_get_int(parms, "hal_param_dtv_es_pts_dts_flag", &dtv_es_pts_dts_flag);
       if (ret < 0)
           ALOGE("str_parms_get_int is error ");
       str_parms_destroy (parms);
       mString.clear();
       ALOGI("dtv_es_pts_dts_flag:%d ", dtv_es_pts_dts_flag);
       return dtv_es_pts_dts_flag;
    } else {
        mString.clear();
        return dtv_es_pts_dts_flag;
    }

}

int dvb_audio_get_cmd_close_status(int demux_id) {
    ALOGV("demux_id %d",demux_id);
    struct str_parms *parms;
    int hal_param_dtv_cmd_close = 0;
    int ret = 0;
    char temp_buf[64] = {0};
    sprintf (temp_buf, "hal_param_dtv_dmx_id=%d", demux_id);
    aml_audioport->setParameters(String8(temp_buf));

    String8 mString = aml_audioport->getParameters(String8("hal_param_dtv_cmd_close"));
    if (mString.size() != 0) {
       parms = str_parms_create_str(mString.c_str());
       ret = str_parms_get_int(parms, "hal_param_dtv_cmd_close", &hal_param_dtv_cmd_close);
       if (ret < 0)
           ALOGE("str_parms_get_int is error ");
       str_parms_destroy (parms);
       mString.clear();
       ALOGI("hal_param_dtv_cmd_close:%d ", hal_param_dtv_cmd_close);
       return hal_param_dtv_cmd_close;
    } else {
        mString.clear();
        return hal_param_dtv_cmd_close;
    }

}
int dvb_audio_get_decoder_fmt(int demux_id) {
    ALOGV("demux_id %d",demux_id);
    struct str_parms *parms;
    int decoder_fmt = 0;
    int ret = 0;
    char temp_buf[64] = {0};
    sprintf (temp_buf, "hal_param_dtv_demux_id=%d", demux_id);
    aml_audioport->setParameters(String8(temp_buf));

    String8 mString = aml_audioport->getParameters(String8("hal_param_dtv_decoder_fmt"));
    if (mString.size() != 0) {
       parms = str_parms_create_str(mString.c_str());
       ret = str_parms_get_int(parms, "hal_param_dtv_decoder_fmt", &decoder_fmt);
       if (ret < 0)
           ALOGE("str_parms_get_int is error ");
       str_parms_destroy (parms);
       mString.clear();
       ALOGI("hal_param_dtv_decoder_fmt:%d ", decoder_fmt);
       return decoder_fmt;
    } else {
        mString.clear();
        return decoder_fmt;
    }

}
int dvb_audio_get_audio_cache(int demux_id) {
    ALOGV("demux_id %d",demux_id);
    struct str_parms *parms;
    int audio_cache = 0;
    int ret = 0;
    char temp_buf[64] = {0};
    sprintf (temp_buf, "hal_param_dtv_demux_id=%d", demux_id);
    aml_audioport->setParameters(String8(temp_buf));

    String8 mString = aml_audioport->getParameters(String8("hal_param_dtv_audio_cache"));
    if (mString.size() != 0) {
       parms = str_parms_create_str(mString.c_str());
       ret = str_parms_get_int(parms, "hal_param_dtv_audio_cache", &audio_cache);
       if (ret < 0)
           ALOGE("str_parms_get_int is error ");
       str_parms_destroy (parms);
       mString.clear();
       ALOGI("hal_param_dtv_audio_cache:%d ", audio_cache);
       return audio_cache;
    } else {
        mString.clear();
        return audio_cache;
    }

}

int dvb_audio_set_param(AUDIO_DTV_PATCH_CMD_TYPE para_type, int demux_id, int val)
{
  switch (para_type) {
      case AUDIO_DTV_PATCH_CMD_OUTPUT_MODE:
        dvb_audio_set_sound_mode(demux_id, val);
        break;
      default:
          ALOGI("unsupport para_type %d", para_type);
    }
    return 0;

}
int dvb_audio_get_param(AUDIO_DTV_PATCH_CMD_TYPE para_type, int demux_id, int *val)
{
    int ret = 0;
    switch (para_type) {
      case AUDIO_DTV_PATCH_CMD_OUTPUT_MODE:
         *val = dvb_audio_get_sound_mode(demux_id);
        break;
     case AUDIO_DTV_PATCH_CMD_ES_PTS_DTS_FLAG:
         *val = dvb_audio_get_es_pts_dts_flag(demux_id);
        break;
     case AUDIO_DTV_PATCH_CMD_CLOSE:
         *val = dvb_audio_get_cmd_close_status(demux_id);
         break;
      case AUDIO_DTV_PATCH_CMD_FMT:
          *val = dvb_audio_get_decoder_fmt(demux_id);
          break;
      case AUDIO_DTV_PATCH_CMD_ES_CACHE:
          *val = dvb_audio_get_audio_cache(demux_id);
          break;
      default:
          ret = -1;
          ALOGI("unsupport para_type %d", para_type);
    }
    return ret;
}

int dvb_audio_get_status(void *status) {
    ALOGI("status %p",status);
    return NO_ERROR;
}//TBD
