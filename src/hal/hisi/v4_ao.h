#pragma once

#include "v4_aud.h"

/* Audio output (speaker) of the MPP V4 audio API. Every symbol is optional:
   a library without them only disables the speaker. Prototypes follow the
   Hi3516EV300 / GK7205V300 SDK (mpi_audio.h); note HI_MPI_AO_SetVolume
   takes (device, dB) there, the older 3-argument form (device, channel, dB)
   in the toolchain's mpi_ao.h does not apply to this generation.
   Frames reuse v4_aud_frm (AUDIO_FRAME_S) and the attributes v4_aud_cnf
   (AIO_ATTR_S), as for the capture side. */

/* HI_DEF_ERR(HI_ID_AO = 22, EN_ERR_LEVEL_ERROR, EN_ERR_BUF_FULL / EN_ERR_BUSY) */
#define V4_AO_ERR_BUF_FULL 0xA016800F
#define V4_AO_ERR_BUSY     0xA0168012

#define V4_AO_VOLUME_MIN (-121)
#define V4_AO_VOLUME_MAX 6

typedef struct {
    unsigned int total, free, busy;
} v4_ao_stat;

typedef struct {
    char available;

    int (*fnSetPubAttr)(int device, v4_aud_cnf *config);
    int (*fnClrPubAttr)(int device);
    int (*fnEnable)(int device);
    int (*fnDisable)(int device);
    int (*fnEnableChn)(int device, int channel);
    int (*fnDisableChn)(int device, int channel);
    int (*fnSendFrame)(int device, int channel, v4_aud_frm *frame, int millis);
    int (*fnClearChnBuf)(int device, int channel);
    int (*fnQueryChnStat)(int device, int channel, v4_ao_stat *stat);
    int (*fnSetVolume)(int device, int volumeDb);
} v4_ao_impl;

static inline void *v4_ao_symbol(v4_aud_impl *aud_lib, const char *name) {
    char goke[64];
    void *fn = aud_lib->handle ? dlsym(aud_lib->handle, name) : NULL;

    /* GK7205V300: libhi_mpi.so is a shim over libgk_api.so's GK_API_* */
    if (!fn && aud_lib->handleGoke && !strncmp(name, "HI_MPI_", 7)) {
        snprintf(goke, sizeof(goke), "GK_API_%s", name + 7);
        fn = dlsym(aud_lib->handleGoke, goke);
    }
    return fn;
}

static inline void v4_ao_load(v4_ao_impl *ao_lib, v4_aud_impl *aud_lib) {
    memset(ao_lib, 0, sizeof(*ao_lib));

    ao_lib->fnSetPubAttr = (int(*)(int, v4_aud_cnf*))
        v4_ao_symbol(aud_lib, "HI_MPI_AO_SetPubAttr");
    ao_lib->fnClrPubAttr = (int(*)(int))
        v4_ao_symbol(aud_lib, "HI_MPI_AO_ClrPubAttr");
    ao_lib->fnEnable = (int(*)(int))
        v4_ao_symbol(aud_lib, "HI_MPI_AO_Enable");
    ao_lib->fnDisable = (int(*)(int))
        v4_ao_symbol(aud_lib, "HI_MPI_AO_Disable");
    ao_lib->fnEnableChn = (int(*)(int, int))
        v4_ao_symbol(aud_lib, "HI_MPI_AO_EnableChn");
    ao_lib->fnDisableChn = (int(*)(int, int))
        v4_ao_symbol(aud_lib, "HI_MPI_AO_DisableChn");
    ao_lib->fnSendFrame = (int(*)(int, int, v4_aud_frm*, int))
        v4_ao_symbol(aud_lib, "HI_MPI_AO_SendFrame");
    ao_lib->fnClearChnBuf = (int(*)(int, int))
        v4_ao_symbol(aud_lib, "HI_MPI_AO_ClearChnBuf");
    ao_lib->fnQueryChnStat = (int(*)(int, int, v4_ao_stat*))
        v4_ao_symbol(aud_lib, "HI_MPI_AO_QueryChnStat");
    ao_lib->fnSetVolume = (int(*)(int, int))
        v4_ao_symbol(aud_lib, "HI_MPI_AO_SetVolume");

    /* The ones playback cannot do without; the rest is best effort */
    ao_lib->available = ao_lib->fnSetPubAttr && ao_lib->fnEnable &&
        ao_lib->fnDisable && ao_lib->fnEnableChn && ao_lib->fnDisableChn &&
        ao_lib->fnSendFrame;
    if (!ao_lib->available)
        HAL_INFO("v4_ao", "Audio output is not supported by this library!\n");
}
