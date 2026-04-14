//#define LOG_NDEBUG 0
#define LOG_TAG "audio_hw_dtvutils_dmx"
#include "tsp_platform.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <cinttypes>
#include <fcntl.h>
#include <AmDemuxWrapper.h>
#include <AmHwMultiDemuxWrapper.h>
#include <AmDmx.h>
#include <dmx.h>
#include "List.h"
#include "RefBase.h"
#include <inttypes.h>
#include <pthread.h>
extern "C" {
#include "aml_malloc_debug.h"
#include "aml_dump_debug.h"
}

static void getVideoEsData(AmHwMultiDemuxWrapper* mDemuxWrapper,int fid,const uint8_t *data, int len, void *user_data) {
//(void)mDemuxWrapper;
(void)fid;
//(void)data;
//(void)len;
(void)user_data;
    mEsDataInfo *mEsData = (mEsDataInfo *)aml_audio_malloc(sizeof(mEsDataInfo));;
    if (!mEsData) {
        return;
    }
    mEsData->data = (uint8_t*)aml_audio_malloc(len);
    if (!mEsData->data) {
        aml_audio_free(mEsData);
        return;
    }
    memcpy(mEsData->data,data,len);
    {
        TSPMutex::Autolock l(mDemuxWrapper->mVideoEsDataQueueLock);
        mDemuxWrapper->queueEsData(mDemuxWrapper->mVideoEsDataQueue,mEsData);
    }

    sp<TSPMessage> msg = mDemuxWrapper->dupNotify();
    msg->setInt32("what", kWhatReadVideo);
    msg->post();
    return;
}
#define  DEMUX_AUDIO_DUMP_PATH "/data/audio/demux_audio.es"
#define  DEMUX_AD_AUDIO_DUMP_PATH "/data/audio/demux_audio_ad.es"
static void dump_demux_data(void *buffer, int size, const char* file_name)
{
   if (get_debug_value(AML_DUMP_AUDIOHAL_DTV)) {
       aml_dump_audio_bitstreams(file_name, buffer, size);
    }
}

static void getAudioEsData(AmHwMultiDemuxWrapper* mDemuxWrapper, int fid, const uint8_t *data, int len, void *user_data) {
//(void)mDemuxWrapper;
(void)fid;
//(void)data;
//(void)len;
(void)user_data;

    if (!mDemuxWrapper || !data) {
       ALOGE("invalid mDemuxWrapper %p data %p", mDemuxWrapper, data);
       return;
    }
    int es_data_len = 0;
    mEsDataInfo* mEsData = (mEsDataInfo*)aml_audio_malloc(sizeof(mEsDataInfo));;
    if (!mEsData) {
        return;
    }
    memset(mEsData, 0, sizeof(mEsDataInfo));
    dmx_non_sec_es_header *es_header = (struct dmx_non_sec_es_header *)(data);
    if (len == (es_header->len + sizeof(struct dmx_non_sec_es_header))) {
        const unsigned char *data_es  = data + sizeof(struct dmx_non_sec_es_header);
        mEsData->data = (uint8_t*)aml_audio_malloc(es_header->len);
        if (mEsData->data) {
           memcpy(mEsData->data, data_es, es_header->len);
        } else {
           ALOGI("malloc mEsData->data failed");
           aml_audio_free(mEsData);
           return;
        }
        es_data_len = mEsData->size = es_header->len;
        mEsData->pts = es_header->pts;
        mEsData->pts_dts_flag = es_header->pts_dts_flag;
        ALOGV("es_header->pts_dts_flag %0x",es_header->pts_dts_flag);
        if (es_header->pts) {
            mDemuxWrapper->last_queue_es_apts = es_header->pts;
        }
        mEsData->used_size = 0;
        //ALOGI("getAudioEsData %p mEsData->size %d mEsData->pts:%" PRIx64 ", cached size:%d",mEsData, mEsData->size,mEsData->pts, mDemuxWrapper->mDemuxEsDataCacheSize);
        dump_demux_data((void *)data_es, es_header->len, DEMUX_AUDIO_DUMP_PATH);
    } else {
        ALOGV("error es data len %d es_header->len %d",len, es_header->len);
        aml_audio_free(mEsData);
        return;
    }

    {
        //TSPMutex::Autolock l(mDemuxWrapper->mAudioEsDataQueueLock);
        mDemuxWrapper->queueEsData(mDemuxWrapper->mAudioEsDataQueue,mEsData);
        mDemuxWrapper->mDemuxEsDataCacheSize += es_data_len;
        //ALOGI("mDemuxWrapper->mDemuxEsDataCacheSize %d mDemuxWrapper %p",mDemuxWrapper->mDemuxEsDataCacheSize,mDemuxWrapper);
        if (mDemuxWrapper->mDemuxEsDataCacheSize >= mDemuxWrapper->mDemuxEsDataCacheMaxThreshold) {
            ALOGW("mDemuxEsDataCacheSize : %d > mDemuxEsDataCacheMaxThreshold %d, too much data, clear it.", mDemuxWrapper->mDemuxEsDataCacheSize, mDemuxWrapper->mDemuxEsDataCacheMaxThreshold);
            mDemuxWrapper->clearPendingEsData(mDemuxWrapper->mAudioEsDataQueue);
            mDemuxWrapper->mDemuxEsDataCacheSize = 0;
        }
    }
    //sp<TSPMessage> msg = mDemuxWrapper->dupNotify();
    //msg->setInt32("what", kWhatReadAudio);
    //msg->post();

}

static void getAudioADEsData(AmHwMultiDemuxWrapper* mDemuxWrapper, int fid, const uint8_t *data, int len, void *user_data) {
//(void)mDemuxWrapper;
(void)fid;
//(void)data;
//(void)len;
(void)user_data;
    mEsDataInfo* mEsData = NULL;
    ALOGV("mDemuxWrapper->adpesmode %d mDemuxWrapper %p",mDemuxWrapper->adpesmode, mDemuxWrapper);
    if (0 == mDemuxWrapper->adpesmode) {
        mEsData = (mEsDataInfo*)aml_audio_malloc(sizeof(mEsDataInfo));
        if (!mEsData) {
           return;
        }
        dmx_non_sec_es_header *es_header = (struct dmx_non_sec_es_header *)(data);
        if ( len == (es_header->len + sizeof(struct dmx_non_sec_es_header))) {
            const unsigned char *data_es  = data + sizeof(struct dmx_non_sec_es_header);
            mEsData->data = (uint8_t*)aml_audio_malloc(es_header->len);
            if (!mEsData->data) {
                aml_audio_free(mEsData);
                return;
            }
            memcpy(mEsData->data, data_es, es_header->len);
            mEsData->size = es_header->len;
            mEsData->pts = es_header->pts;
            mEsData->used_size = 0;
            mEsData->adfade= 0;
            mEsData->adpan= 0;
            ALOGV("getAudioADEsData %d mEsData->size %d mEsData->pts %" PRId64 "",len,mEsData->size,mEsData->pts);
            dump_demux_data((void *)data_es, es_header->len, DEMUX_AD_AUDIO_DUMP_PATH);
        } else {
            ALOGI("error es data len %d es_header->len %d",len, es_header->len);
            aml_audio_free(mEsData);
            return;
        }
    } else {
        //AM_AD_Data_t *ad = (AM_AD_Data_t *)user_data;
        //AM_ErrorCode_t ret=AM_PES_Decode((mDemuxWrapper->peshandle), (uint8_t *)data, len);
        ST_Aduserdata *paddata=(ST_Aduserdata *)user_data;
        mEsData = (mEsDataInfo*)aml_audio_malloc(sizeof(mEsDataInfo));;
        if (!mEsData) {
            return;
        }
        mEsData->data = (uint8_t*)aml_audio_malloc(len);
        if (!mEsData->data) {
            aml_audio_free(mEsData);
            return;
        }
        memcpy(mEsData->data, data, len);
        mEsData->size = len;
        mEsData->pts = paddata->adpts;
        mEsData->used_size = 0;
        mEsData->adfade= paddata->fade;
        mEsData->adpan= paddata->pan;
        dump_demux_data((void *)data, len, DEMUX_AD_AUDIO_DUMP_PATH);
        ALOGV("getADAudioEsData %d mEsData->size %d mEsData->pts %" PRId64 " \n",len,mEsData->size,mEsData->pts);
    }

    if (mEsData->pts > 0 ) {
        if (!mDemuxWrapper->Last_AD_EsData) {
            mDemuxWrapper->Last_AD_EsData = mEsData;
            return;
        } else {
            mEsDataInfo* tmp_EsData = NULL;
            tmp_EsData = mEsData;
            mEsData = mDemuxWrapper->Last_AD_EsData;
            mDemuxWrapper->Last_AD_EsData = tmp_EsData;
        }
    } else {
        if (mDemuxWrapper->Last_AD_EsData) {
            mDemuxWrapper->Last_AD_EsData->data = (uint8_t*)aml_audio_realloc(mDemuxWrapper->Last_AD_EsData->data, mDemuxWrapper->Last_AD_EsData->size + mEsData->size);
            memcpy(mDemuxWrapper->Last_AD_EsData->data + mDemuxWrapper->Last_AD_EsData->size, mEsData->data, mEsData->size);
            mDemuxWrapper->Last_AD_EsData->size += mEsData->size;
        }
        aml_audio_free(mEsData->data);
        aml_audio_free(mEsData);
        return;
    }

    {
        //TSPMutex::Autolock l(mDemuxWrapper->mAudioADEsDataQueueLock);
        mDemuxWrapper->queueEsData(mDemuxWrapper->mAudioADEsDataQueue,mEsData);
        ALOGV("mAudioADEsDataQueue size %zu",mDemuxWrapper->mAudioADEsDataQueue.size());
    }

}

AmHwMultiDemuxWrapper::AmHwMultiDemuxWrapper() {
    ALOGI("AmHwMultiDemuxWrapper \n");
    AmDmxDevice = new AM_DMX_Device(this);
    filtering_aud_pid  = 0x1fff;
    filtering_aud_ad_pid  = 0x1fff;
    last_queue_es_apts = -1;
    mDemuxEsDataCacheSize = 0;
    mDemuxEsDataCacheMaxThreshold = property_get_int32("vendor.dvb.audio_es.cache_size", 10) * 1024 * 1024;
    ALOGI("mDemuxEsDataCacheMaxThreshold: %d", mDemuxEsDataCacheMaxThreshold);
    ADuserdata.adpts = 0;
    ADuserdata.fade = 0;
    ADuserdata.pan = 0;
    adpesmode = 0;
    mDemuxPara.vid_id = 0x1fff;


    mDemuxPara.aud_id = 0x1fff;
    mDemuxPara.aud_ad_id  = 0x1fff;
    mDemuxPara.aud_fmt  = -1;
    mDemuxPara.aud_ad_fmt = -1;
    mDemuxPara.aud_fd  = -1;
    mDemuxPara.aud_ad_fd = -1;

    mDemuxPara.sub_id = 0x1fff;
    mDemuxPara.vid_fmt = -1;
    mDemuxPara.sub_type = -1;
    mDemuxPara.drm_mode = AM_AV_NO_DRM;
    mDemuxPara.cntl_fd = -1;
    mDemuxPara.device_type = 0;
    mDemuxPara.dev_no = 0;
    mDemuxPara.pkg_fmt = PFORMAT_TS;
    mDemuxPara.vid_fd = -1;
    mDemuxPara.security_mem_level = 0;
    mDemuxPara.dsc_fd = NULL;
    Last_AD_EsData = NULL;
    mFastExitFlag = false;
    pthread_mutex_init(&EsDataQueueMutex, NULL);
    pthread_cond_init(&EsDataQueueCond, NULL);
}

AmHwMultiDemuxWrapper::~AmHwMultiDemuxWrapper() {
    ALOGI("~AmHwMultiDemuxWrapper \n");
    AmDmxDevice->AM_DMX_Close();
    AmDmxDevice  = NULL;
    filtering_aud_pid  = 0x1fff;
    filtering_aud_ad_pid  = 0x1fff;
    {
        //TSPMutex::Autolock l(mVideoEsDataQueueLock);
        clearPendingEsData(mVideoEsDataQueue);
    }
    {
        //TSPMutex::Autolock l(mAudioEsDataQueueLock);
        clearPendingEsData(mAudioEsDataQueue);
    }
    {
        //TSPMutex::Autolock l(mAudioADEsDataQueueLock);
        clearPendingEsData(mAudioADEsDataQueue);
    }
    pthread_mutex_destroy(&EsDataQueueMutex);
    pthread_cond_destroy(&EsDataQueueCond);
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperOpen(Am_DemuxWrapper_OpenPara_t *mPara) {
    if (AmDmxDevice == NULL )  {
       ALOGE("AmDmxDevice is NULL");
       return AM_Dmx_ERROR;
    }
    memcpy(&mDemuxPara,mPara,sizeof(Am_DemuxWrapper_OpenPara_t));
    AmDmxDevice->AM_DMX_Open(mDemuxPara.dev_no);
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperSetTSSource(Am_DemuxWrapper_OpenPara_t *para,const AM_DevSource_t src) {
    (void) para;
    (void) src;
    mDemuxPara.dev_no = src;
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperStart(void) {

    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperWriteData(Am_TsPlayer_Input_buffer_t* Pdata, int *pWroteLen, uint64_t timeout) {
    if (AmDmxDevice->AM_DMX_WriteTs(Pdata->data,Pdata->size,timeout) < 0)
        return AM_Dmx_ERROR;

    return AM_Dmx_SUCCESS;
}

void ts_wait_time(struct timespec *ts, uint32_t time)
{
    clock_gettime(CLOCK_REALTIME, ts);
    ts->tv_sec += time / 1000000;
    ts->tv_nsec += (time * 1000) % 1000000000;
    if (ts->tv_nsec >= 1000000000) {
        ts->tv_sec++;
        ts->tv_nsec -=1000000000;
    }
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperReadData(int pid, mEsDataInfo **mEsData,uint64_t timeout) {
    //(void) pid;
    //(void) mEsData;
    *mEsData = NULL;
    if (mFastExitFlag) {
        return AM_Dmx_SUCCESS;
    }
    if (pid == mDemuxPara.vid_id) {
        TSPMutex::Autolock l(mVideoEsDataQueueLock);
        *mEsData = dequeueEsData(mVideoEsDataQueue, timeout);
    } else if (pid == mDemuxPara.aud_id){
        //TSPMutex::Autolock l(mAudioEsDataQueueLock);
        *mEsData = dequeueEsData(mAudioEsDataQueue, timeout);
        if (*mEsData) {
            mDemuxEsDataCacheSize -= (*mEsData)->size;
            //ALOGI("AmDemuxWrapperReadData: mDemuxEsDataCacheSize: %d, mEsData->size: %d", mDemuxEsDataCacheSize, (*mEsData)->size);
        }
    } else if (pid == mDemuxPara.aud_ad_id) {
         //TSPMutex::Autolock l(mAudioADEsDataQueueLock);
         ALOGV("%s mAudioADEsDataQueue size %zu mDemuxPara.aud_ad_id %d", __FUNCTION__,mAudioADEsDataQueue.size(), mDemuxPara.aud_ad_id);
        *mEsData = dequeueEsData(mAudioADEsDataQueue, timeout);
    }

    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperFlushData(int pid) {
    (void) pid;
    {
        TSPMutex::Autolock l(mAudioEsDataQueueLock);
        clearPendingEsData(mAudioEsDataQueue);
    }
    {
        TSPMutex::Autolock l(mAudioADEsDataQueueLock);
        clearPendingEsData(mAudioADEsDataQueue);
    }
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperFastExit() {
    mFastExitFlag = true;
    pthread_mutex_lock(&EsDataQueueMutex);
    pthread_cond_signal(&EsDataQueueCond);
    pthread_mutex_unlock(&EsDataQueueMutex);
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperPause(void) {
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperResume(void) {
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperSetADAudioParam(int aid, AM_AV_AFormat_t afmt, int pesmode ) {

   if (AmDmxDevice == NULL )  {
       ALOGE("AmDmxDevice is NULL");
       return AM_Dmx_ERROR;
    }

    struct dmx_pes_filter_params aparam;
    int aud_format;
    memset(&aparam, 0, sizeof(aparam));
    int fid_audio = 0;
    mDemuxPara.aud_ad_id = aid;
    mDemuxPara.aud_ad_fmt = afmt;
    switch (afmt) {
       case ACODEC_FMT_MPEG:
       case ACODEC_FMT_MPEG1:
       case ACODEC_FMT_MPEG2:
           aud_format = AUDIO_MPX;
           break;
       case ACODEC_FMT_AC3:
       case ACODEC_FMT_EAC3:
           aud_format = AUDIO_AC3;
           break;
       case ACODEC_FMT_AC4:
          aud_format = AUDIO_AC4;
          break;
       case ACODEC_FMT_AAC:
           aud_format = AUDIO_AAC_ADTS;
           break;
       case ACODEC_FMT_AAC_LATM:
          aud_format = AUDIO_AAC_LOAS;
          break;
       case ACODEC_FMT_DTS:
          aud_format = AUDIO_DTS;
          break;
       case ACODEC_FMT_MHAS:
          aud_format = AUDIO_MHAS;
          break;
       default:
          aud_format = AUDIO_UNKNOWN;
          break;
    }
    aparam.pid = aid;
    aparam.input = DMX_IN_FRONTEND;
    aparam.output = DMX_OUT_TAP;
    if (pesmode)
    {
        //aparam.pes_type = DMX_PES_TELETEXT0; //need fix bug on multi-demux
        aparam.pes_type = DMX_PES_AUDIO3;
        this->adpesmode=1;
    }
    else
    {
        aparam.pes_type = DMX_PES_AUDIO0;
        aparam.flags |= DMX_ES_OUTPUT;
        this->adpesmode=0;
    }
/*
    if (mDemuxPara.security_mem_level == 10) {
        aparam.flags |= DMX_MEM_SEC_LEVEL1;
        aparam.flags |= ((aud_format & 0xff) << DMX_AUDIO_FORMAT_BIT);
    } else if (mDemuxPara.security_mem_level == 11) {
        aparam.flags |= DMX_MEM_SEC_LEVEL2;
        aparam.flags |= ((aud_format & 0xff) << DMX_AUDIO_FORMAT_BIT);
    } else if (mDemuxPara.security_mem_level == 12) {
        aparam.flags |= DMX_MEM_SEC_LEVEL3;
        aparam.flags |= ((aud_format & 0xff) << DMX_AUDIO_FORMAT_BIT);
    }
*/
    if (pesmode && mDemuxPara.security_mem_level) {
        aud_format = MEDIA_PES_SUB;
    }

    aparam.flags |= mDemuxPara.security_mem_level;
    aparam.flags |= ((aud_format & 0xff) << DMX_AUDIO_FORMAT_BIT);
    ALOGI("AM_DMX_SetPesFilter sec level %0x",mDemuxPara.security_mem_level);

    //aparam.flags |= DMX_OUTPUT_RAW_MODE;
    AmDmxDevice->AM_DMX_AllocateFilter(&fid_audio);
    if (pesmode)
    {
        #define AD_BUF_SIZE (2*768*1024)
        memset(&(this->ADuserdata),0,sizeof(ST_Aduserdata));
        AmDmxDevice->AM_DMX_SetCallback(fid_audio, getAudioADEsData, &(this->ADuserdata));
        AmDmxDevice->AM_DMX_SetBufferSize(fid_audio, AD_BUF_SIZE);
    }
    else
    {
        AmDmxDevice->AM_DMX_SetCallback(fid_audio, getAudioADEsData, NULL);
        AmDmxDevice->AM_DMX_SetBufferSize(fid_audio, 1024 * 1024);
    }
    ALOGI("AM_DMX_SetPesFilter aparam.flags %0x",aparam.flags);
    AmDmxDevice->AM_DMX_SetPesFilter(fid_audio, &aparam);
    mDemuxPara.aud_ad_fd = fid_audio;
    ALOGI("aud_ad_fd %d",fid_audio);
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperOpenAD(int aid, AM_AV_AFormat_t afmt, int pesmode ) {
   if (AmDmxDevice == NULL )  {
       ALOGE("AmDmxDevice is NULL");
       return AM_Dmx_ERROR;
    }
    AmDemuxWrapperSetADAudioParam(aid, afmt, pesmode);
    Last_AD_EsData = NULL;
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperStartAD() {
    if (AmDmxDevice == NULL )  {
       ALOGE("AmDmxDevice is NULL");
       return AM_Dmx_ERROR;
    }
    AmDmxDevice->AM_DMX_StartFilter(mDemuxPara.aud_ad_fd);
    ALOGI("mDemuxPara.aud_ad_fd %d",mDemuxPara.aud_ad_fd);
    filtering_aud_ad_pid = mDemuxPara.aud_ad_id;
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperStopAD() {
    if (AmDmxDevice == NULL )  {
       ALOGE("AmDmxDevice is NULL");
       return AM_Dmx_ERROR;
    }
    AmDmxDevice->AM_DMX_StopFilter(mDemuxPara.aud_ad_fd);
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperCloseAD() {
    if (AmDmxDevice == NULL )  {
       ALOGE("AmDmxDevice is NULL");
       return AM_Dmx_ERROR;
    }
    {
        TSPMutex::Autolock l(mAudioADEsDataQueueLock);
        clearPendingEsData(mAudioADEsDataQueue);
    }
    AmDmxDevice->AM_DMX_FreeFilter(mDemuxPara.aud_ad_fd);
    filtering_aud_ad_pid  = 0x1fff;
    if (Last_AD_EsData) {
        aml_audio_free(Last_AD_EsData);
        Last_AD_EsData = NULL;
    }
    clearPendingEsData(mAudioADEsDataQueue);
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperSetAudioParam(int aid, AM_AV_AFormat_t afmt) {

    if (AmDmxDevice == NULL )  {
        ALOGE("AmDmxDevice is NULL");
        return AM_Dmx_ERROR;
    }
    struct dmx_pes_filter_params aparam;
    int aud_format;
    memset(&aparam, 0, sizeof(aparam));
    int fid_audio = 0;
    mDemuxPara.aud_id = aid;
    mDemuxPara.aud_fmt = afmt;
    switch (afmt) {
       case ACODEC_FMT_MPEG:
       case ACODEC_FMT_MPEG1:
       case ACODEC_FMT_MPEG2:
           aud_format = AUDIO_MPX;
           break;
       case ACODEC_FMT_AC3:
       case ACODEC_FMT_EAC3:
           aud_format = AUDIO_AC3;
           break;
       case ACODEC_FMT_AC4:
          aud_format = AUDIO_AC4;
          break;
       case ACODEC_FMT_AAC:
           aud_format = AUDIO_AAC_ADTS;
           break;
       case ACODEC_FMT_AAC_LATM:
          aud_format = AUDIO_AAC_LOAS;
          break;
       case ACODEC_FMT_DTS:
          aud_format = AUDIO_DTS;
          break;
       case ACODEC_FMT_MHAS:
          aud_format = AUDIO_MHAS;
          break;
       default:
          aud_format = AUDIO_UNKNOWN;
          break;
    }
    aparam.pid = aid;
    aparam.pes_type = DMX_PES_AUDIO0;
    //aparam.pes_type = DMX_PES_VIDEO0;
    aparam.input = DMX_IN_FRONTEND;
    aparam.output = DMX_OUT_TAP;
    aparam.flags |= DMX_ES_OUTPUT;
/*
    if (mDemuxPara.security_mem_level == 10) {
        aparam.flags |= DMX_MEM_SEC_LEVEL1;
    aparam.flags |= ((aud_format & 0xff) << DMX_AUDIO_FORMAT_BIT);
    } else if (mDemuxPara.security_mem_level == 11) {
    aparam.flags |= DMX_MEM_SEC_LEVEL2;
    aparam.flags |= ((aud_format & 0xff) << DMX_AUDIO_FORMAT_BIT);
    } else if (mDemuxPara.security_mem_level == 12) {
    aparam.flags |= DMX_MEM_SEC_LEVEL3;
    aparam.flags |= ((aud_format & 0xff) << DMX_AUDIO_FORMAT_BIT);
}
*/
    aparam.flags |= mDemuxPara.security_mem_level;
    aparam.flags |= ((aud_format & 0xff) << DMX_AUDIO_FORMAT_BIT);
    ALOGI("AM_DMX_SetPesFilter sec level %0x",mDemuxPara.security_mem_level);

    //aparam.flags |= DMX_OUTPUT_RAW_MODE;
    AmDmxDevice->AM_DMX_AllocateFilter(&fid_audio);
    AmDmxDevice->AM_DMX_SetCallback(fid_audio, getAudioEsData, NULL);
    AmDmxDevice->AM_DMX_SetBufferSize(fid_audio, 1024 * 1024);
    ALOGI("AM_DMX_SetPesFilter aparam.flags %0x",aparam.flags);
    AmDmxDevice->AM_DMX_SetPesFilter(fid_audio, &aparam);
    mDemuxPara.aud_fd = fid_audio;
    ALOGI("fid_audio %d",fid_audio);
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperOpenMain(int aid, AM_AV_AFormat_t afmt) {
    if (AmDmxDevice == NULL )  {
       ALOGE("AmDmxDevice is NULL");
       return AM_Dmx_ERROR;
    }
    AmDemuxWrapperSetAudioParam(aid, afmt);
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperStartMain() {
     if (AmDmxDevice == NULL )  {
       ALOGE("AmDmxDevice is NULL");
       return AM_Dmx_ERROR;
    }
    AmDmxDevice->AM_DMX_StartFilter(mDemuxPara.aud_fd);
    filtering_aud_pid = mDemuxPara.aud_id;
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperStopMain() {
    if (AmDmxDevice == NULL )  {
       ALOGE("AmDmxDevice is NULL");
       return AM_Dmx_ERROR;
    }
    AmDmxDevice->AM_DMX_StopFilter(mDemuxPara.aud_fd);
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperCloseMain() {
    if (AmDmxDevice == NULL )  {
       ALOGE("AmDmxDevice is NULL");
       return AM_Dmx_ERROR;
    }
    AmDmxDevice->AM_DMX_FreeFilter(mDemuxPara.aud_fd);
    filtering_aud_pid  = 0x1fff;
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperSetAudioDescParam(int aid, AM_AV_AFormat_t afmt) {
        (void) aid;
    (void) afmt;
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperSetSubtitleParam(int sid, int stype) {
    (void) sid;
    (void) stype;
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperSetVideoParam(int vid, AM_AV_VFormat_t vfmt) {
    ALOGI("AmDemuxWrapperSetVideoParam \n");
    struct dmx_pes_filter_params vparam;
    memset(&vparam, 0, sizeof(vparam));
    int fid_video = 0;
    mDemuxPara.vid_id = vid;
    mDemuxPara.vid_fmt = vfmt;
    vparam.pid = mDemuxPara.vid_id;
    vparam.pes_type = DMX_PES_VIDEO0;
    vparam.input = DMX_IN_FRONTEND;
    vparam.output = DMX_OUT_TAP;
    vparam.flags |= DMX_ES_OUTPUT;
    vparam.flags |= DMX_OUTPUT_RAW_MODE;

    AmDmxDevice->AM_DMX_AllocateFilter(&fid_video);
    AmDmxDevice->AM_DMX_SetCallback(fid_video, getVideoEsData, NULL);
    AmDmxDevice->AM_DMX_SetBufferSize(fid_video, 200*1024);
    AmDmxDevice->AM_DMX_SetPesFilter(fid_video, &vparam);
    AmDmxDevice->AM_DMX_StartFilter(fid_video);

    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperGetStates (int * value , int statetype) {
    (void) value;
    (void) statetype;
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperStop(void) {
    return AM_Dmx_SUCCESS;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::AmDemuxWrapperClose(void) {
    return AM_Dmx_SUCCESS;
}

void AmHwMultiDemuxWrapper::AmDemuxSetNotify(const sp<TSPMessage> & msg) {
     mNotify = msg;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::queueEsData(List<mEsDataInfo*>& mEsDataQueue,mEsDataInfo *mEsData) {

    pthread_mutex_lock(&EsDataQueueMutex);
    mEsDataQueue.push_back(mEsData);
    pthread_cond_signal(&EsDataQueueCond);
    pthread_mutex_unlock(&EsDataQueueMutex);
    return AM_Dmx_SUCCESS;
}

mEsDataInfo* AmHwMultiDemuxWrapper::dequeueEsData(List<mEsDataInfo*>& mEsDataQueue,uint64_t timeout) {

    pthread_mutex_lock(&EsDataQueueMutex);
    mEsDataInfo *mEsData = NULL;
    if (mEsDataQueue.empty()) {
        struct timespec ts;
        ts_wait_time(&ts, timeout);
        int ret = pthread_cond_timedwait(&EsDataQueueCond, &EsDataQueueMutex, &ts);
        if (ret == TIMED_OUT) {
            ALOGV("dequeueEsData timeout !!!");
        }
    } else {
        mEsData = *mEsDataQueue.begin();
        mEsDataQueue.erase(mEsDataQueue.begin());
    }
    pthread_mutex_unlock(&EsDataQueueMutex);
    return mEsData;
}

AM_DmxErrorCode_t AmHwMultiDemuxWrapper::clearPendingEsData(List<mEsDataInfo*>& mEsDataQueue) {
    pthread_mutex_lock(&EsDataQueueMutex);
    List<mEsDataInfo *>::iterator it = mEsDataQueue.begin();
    while (it != mEsDataQueue.end()) {
        mEsDataInfo *mEsData = *it;
        if (mEsData) {
           if (mEsData->data) {
               aml_audio_free(mEsData->data);
           }
           aml_audio_free(mEsData);
        }
        ++it;
    }
    mEsDataQueue.clear();
    pthread_mutex_unlock(&EsDataQueueMutex);
    return AM_Dmx_SUCCESS;
}


