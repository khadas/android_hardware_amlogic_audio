/*
 *   The confidential and proprietary information contained in this file may
 *   only be used by a person authorized under and to the extent permitted
 *   by a subsisting licensing agreement from the owner.
 *
 *   This entire notice must be reproduced on all copies of this file
 *   and copies of this file may only be made by a person if such person is
 *   permitted to do so under the terms of a subsisting license agreement
 *   from the owner.
 */

 #ifndef _IVA_AUDIO_DLC_HPP_
 #define _IVA_AUDIO_DLC_HPP_

 #include "iva_audio_dlc_common.h"

 #ifdef __cplusplus
 extern "C"
 {
 #endif

     /**
      * @brief audio DLC(Dynamic Loudness Control) module initialize function
      *
      * @param pt_dlc_param input parameter structure pointer for initializing audio DLC module
      * @return aai_iva_dlc_handle_t audio DLC module handle
      */
     __attribute ((visibility("default"))) aai_iva_dlc_handle_t aai_iva_dlc_init(aai_iva_dlc_param_t *pt_dlc_param);

     /**
      * @brief audio DLC(Dynamic Loudness Control) module get the current parameters
      *
      * @param iva_dlc_handle audio DLC module module handle
      * @param pt_dlc_param input parameter structure pointer for getting the current parameters
      * @return IVA_STATUS_E status: 0 if successful, nonzero otherwise
      */
     __attribute ((visibility("default"))) IVA_STATUS_E aai_iva_dlc_param_get(aai_iva_dlc_handle_t iva_dlc_handle,
                                          aai_iva_dlc_param_t *pt_dlc_param);

     /**
      * @brief audio DLC(Dynamic Loudness Control) module set adjustable parameters
      * @note  only supports dynamic setting of target loudness
      *
      * @param iva_dlc_handle audio DLC module module handle
      * @param pt_dlc_param input parameter structure pointer for setting adjustable parameters
      * @return IVA_STATUS_E status: 0 if successful, nonzero otherwise
      */
     __attribute ((visibility("default"))) IVA_STATUS_E aai_iva_dlc_param_set(aai_iva_dlc_handle_t iva_dlc_handle,
                                          aai_iva_dlc_param_t *pt_dlc_param);

     /**
      * @brief audio DLC(Dynamic Loudness Control) module processing once
      *
      * @param iva_dlc_handle audio DLC module module handle
      * @param pt_dlc_input input structure pointer
      * @param pt_dlc_output output struct pointer
      * @return IVA_STATUS_E Status: 0 if successful, nonzero otherwise
      */
     __attribute ((visibility("default"))) IVA_STATUS_E aai_iva_dlc_process(aai_iva_dlc_handle_t iva_dlc_handle,
                                        aai_iva_dlc_input_t *pt_dlc_input,
                                        aai_iva_dlc_output_t *pt_dlc_output);

     /**
      * @brief audio DLC(Dynamic Loudness Control) module destroy function
      *
      * @param iva_dlc_handle audio DLC module module handle
      * @return IVA_STATUS_E status: 0 if successful, nonzero otherwise
      */
     __attribute ((visibility("default"))) IVA_STATUS_E aai_iva_dlc_deinit(aai_iva_dlc_handle_t iva_dlc_handle);

 #ifdef __cplusplus
 }
 #endif

 #endif
