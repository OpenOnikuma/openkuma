#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

/*
 *  板级配置选择
*/

// #define CONFIG_BOARD_JL701N_DEMO
// #define CONFIG_BOARD_JL701N_KBOX      //k歌音箱板级
// #define CONFIG_BOARD_JL701N_SOUNDCARD
// #define CONFIG_BOARD_JL701N_A90
// #define CONFIG_BOARD_JL701N_BTEMITTER //该板级暂不支持
// #define CONFIG_BOARD_JL701N_SMARTBOX
// #define CONFIG_BOARD_JL701N_TWS_BOX
// #define CONFIG_BOARD_JL701N_UNISOUND_BOX
// #define CONFIG_BOARD_JL701N_WIRELESS_1TN
// #define CONFIG_BOARD_JL701N_WIRELESS_1T4
#define CONFIG_BOARD_JL701N_WIRELESS_2T1_DUPLEX
// #define CONFIG_BOARD_JL701N_WIRELESS_2T1_SIMPLEX
// #define CONFIG_BOARD_JL701N_TEST

#include "media/audio_def.h"
#include "board_jl701n_demo/board_jl701n_demo_cfg.h"
#include "board_jl701n_kbox/board_jl701n_kbox_cfg.h"
#include "board_jl701n_soundcard/board_jl701n_soundcard_cfg.h"
#include "board_jl701n_btemitter/board_jl701n_btemitter_cfg.h"
#include "board_jl701n_smartbox/board_jl701n_smartbox_cfg.h"
#include "board_jl701n_tws_box/board_jl701n_tws_box_cfg.h"
#include "board_jl701n_unisound/board_jl701n_unisound_cfg.h"
#include "board_jl701n_wireless_1tN/board_jl701n_wireless_1tN_cfg.h"
#include "board_jl701n_wireless_1t4/board_jl701n_wireless_1t4_cfg.h"
#include "board_jl701n_wireless_2t1_duplex/board_jl701n_wireless_2t1_duplex_cfg.h"
#include "board_jl701n_wireless_2t1_simplex/board_jl701n_wireless_2t1_simplex_cfg.h"
#include "board_jl701n_test/board_jl701n_test_cfg.h"


#endif
