#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
void bridge_audio_start(void);
void bridge_fill(int16_t *stereo, int frames);
void bridge_load_peer(char *name, size_t cap);
bool bridge_load_peer_bda(uint8_t bda[6]);
void bridge_save_peer_bda(const uint8_t bda[6]);
