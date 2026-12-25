// Copyright 2016-2017 Espressif Systems (Shanghai) PTE LTD
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at

//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#undef false
#undef true
#include "i_system.h"

#include "oled.h"
#include "doomek.h"
#include "g_game.h"

void doom_task(void *pvParameters)
{
    // No music (the buzzer plays the sound effects), draw as fast as possible
    char const *argv[] = {"doom", "-nomusic", "-uncapped"};
    G_BotTiccmd = doomek_ticcmd;
    doomek_stats.title_delay = 35 * 6;         // 6 s of the title screen after power-up
    doom_main(sizeof(argv)/sizeof(argv[0]), argv);
}

void app_main()
{
    oled_init();
    BaseType_t created=xTaskCreatePinnedToCore(&doom_task, "doom", 22480, NULL, 5, NULL, 0);
    configASSERT(created==pdPASS);
}
