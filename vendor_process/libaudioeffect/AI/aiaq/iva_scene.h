/*
* Copyright (C) 2023 Amlogic Corporation.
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

#ifndef AAI_IVA_SCENE_H
#define AAI_IVA_SCENE_H

#include "iva.h"
#include "iva_scene_common.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * aai_iva_scene_init          create and initialize module handle
     * @param  pt_scene_param      input parameter struct pointer
     * @return                     module handle
     */
    aai_iva_scene_handle_t aai_iva_scene_init(aai_iva_scene_param_t *pt_scene_param);

    /**
     * aai_iva_scene_param_get     get module parameters
     * @param  iva_scene_handle    module handle
     * @param  pt_scene_param      input parameter struct pointer
     * @return                     status
     */
    IVA_STATUS_E aai_iva_scene_param_get(aai_iva_scene_handle_t iva_scene_handle,
                                         aai_iva_scene_param_t *pt_scene_param);

    /**
     * aai_iva_scene_param_set     set module parameters
     * @param  iva_scene_handle    module handle
     * @param  pt_scene_param      input parameter struct pointer
     * @return                     status
     */
    IVA_STATUS_E aai_iva_scene_param_set(aai_iva_scene_handle_t iva_scene_handle,
                                         aai_iva_scene_param_t *pt_scene_param);

    /**
     * aai_iva_scene_process       module processing once
     * @param  iva_scene_handle    module handle
     * @param  pt_scene_input      input struct pointer
     * @param  pt_scene_output     output struct pointer
     * @return                     status
     */
    IVA_STATUS_E aai_iva_scene_process(aai_iva_scene_handle_t iva_scene_handle,
                                       aai_iva_scene_input_t *pt_scene_input,
                                       aai_iva_scene_output_t *pt_scene_output);

    /**
     * aai_iva_scene_reset         module reset
     * @param  iva_scene_handle    module handle
     * @return                     status
     */
    IVA_STATUS_E aai_iva_scene_reset(aai_iva_scene_handle_t iva_scene_handle);

    /**
     * aai_iva_scene_clear         release resource for output struct
     * @param  pt_scene_output     output struct pointer
     * @return                     status
     * @note                       it is a empty function in audio API
     */
    IVA_STATUS_E aai_iva_scene_clear(aai_iva_scene_output_t *pt_scene_output);

    /**
     * aai_iva_scene_deinit        release module handle
     * @param  iva_scene_handle    module handle
     * @return                     status
     */
    IVA_STATUS_E aai_iva_scene_deinit(aai_iva_scene_handle_t iva_scene_handle);

#ifdef __cplusplus
}
#endif

#endif
