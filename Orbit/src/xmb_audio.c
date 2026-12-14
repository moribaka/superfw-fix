#include <stdint.h>
#include "common.h"
#include "gbahw.h"
#include "supercard_driver.h"

#define AUDIO_REG(offset) (*(volatile uint16_t *)(0x04000000 + (offset)))

enum {
  WaveEnable = 0x70, WaveLevel = 0x72, WavePitch = 0x74,
  SoundPan = 0x80, WaveRAM = 0x90,
  SoundMix = 0x82,
  SoundEnable = 0x84,
  SoundBias = 0x88,
  PwmRateMask = 3 << 14,
  PwmRate65536 = 1 << 14,
  FifoA = 0x040000a0,
  SampleTimerData = 0x100,
  SampleTimerControl = 0x102,
  EndTimerData = 0x104,
  EndTimerControl = 0x106,
  FifoAReset = 1 << 11,
  FifoAStereo = 3 << 8,
  FifoAFullVolume = 1 << 2,
  DmaRepeat = 1 << 9,
  DmaFifo = 3 << 12,
  TimerEnable = 1 << 7,
  TimerIRQ = 1 << 6,
  TimerCascade = 1 << 2,
  // OBJ 的前 17 个图块保留给设置图标，其余存放当前音效。
  SoundOffset = 17*256,
  FifoWords = 4,
};

static const uint32_t *xmb_sound_asset, *xmb_loaded_clip;
static volatile uint32_t *const samples = (volatile uint32_t *)(MEM_VRAM_OBJS + SoundOffset);
static uint16_t xmb_original_bias;

void xmb_audio_init(const void *asset) {
  xmb_sound_asset = asset;
  xmb_loaded_clip = NULL;
  xmb_original_bias = AUDIO_REG(SoundBias);
  AUDIO_REG(SoundBias) = (xmb_original_bias & ~PwmRateMask) | PwmRate65536;
  AUDIO_REG(SoundEnable) = 0x80;
  // 菜单内保持采样时钟连续，切换音效只重置 FIFO 和结束计数。
  AUDIO_REG(SampleTimerData) = (uint16_t)-1280;
  AUDIO_REG(SampleTimerControl) = TimerEnable;
}

void xmb_audio_stop(void) {
  AUDIO_REG(EndTimerControl) = 0;
  DMA_CTL(1) = 0;
  AUDIO_REG(SoundMix) = FifoAReset;
  REG_IE &= ~XMB_AUDIO_IRQ;
}

__attribute__((noinline)) void xmb_audio_shutdown(void) {
  xmb_audio_stop();
  AUDIO_REG(SampleTimerControl) = 0;
  AUDIO_REG(SoundEnable) = 0;
  REG_IF = XMB_AUDIO_IRQ;
  AUDIO_REG(SoundBias) = xmb_original_bias;
}

// 出击声预先放进 OBJ 显存，加载覆盖 SDRAM 后仍能从冲击段开始播放。
enum { ThrustOffset = 5120, LaunchBytes = 11648, MenuBytes = 10368 };

static void orbit_pcm(const volatile uint32_t *source, unsigned size) {
  for (unsigned i = 0; i < FifoWords; ++i)
    *(volatile uint32_t*)FifoA = source[i];

  DMA_SAD(1) = (uintptr_t)(source + FifoWords);
  DMA_DAD(1) = FifoA;
  DMA_CTL(1) = (uint32_t)(DMA_ENABLE | DMA_TRANSFER32 | DMA_DST_FIXED | DmaRepeat | DmaFifo) << 16;
  AUDIO_REG(EndTimerData) = (uint16_t)(64-size);
  REG_IE |= XMB_AUDIO_IRQ;
  AUDIO_REG(EndTimerControl) = TimerEnable | TimerIRQ | TimerCascade;
  AUDIO_REG(SoundMix) = FifoAStereo | FifoAFullVolume;
}

// 波表声部维持涡轮音。点火 PCM 结束后，读盘进度继续推动音高。
void orbit_engine_start(void) {
  static const uint16_t wave[] = {0xcb89,0xefff,0xbccd,0x899a,0x6777,0x4455,0x1001,0x5623};
  AUDIO_REG(WaveEnable) = 0x40;
  for (int i=0; i<8; ++i) AUDIO_REG(WaveRAM+2*i) = wave[i];
  AUDIO_REG(WaveEnable) = 0x80;
  AUDIO_REG(WaveLevel) = 0x2000;
  AUDIO_REG(SoundPan) = 0x4477;
  AUDIO_REG(WavePitch) = 0x8000 | 1080;
}

void orbit_engine_pitch(unsigned pitch) {
  AUDIO_REG(WavePitch) = pitch;
}

void orbit_engine_stop(void) {
  AUDIO_REG(WaveEnable) = 0;
  AUDIO_REG(SoundPan) = 0;
}

void orbit_thrust(void) {
  uint16_t ime = REG_IME;
  REG_IME = 0;
  xmb_audio_stop();
  REG_IF = XMB_AUDIO_IRQ;
  orbit_pcm(samples+ThrustOffset/4,LaunchBytes-ThrustOffset);
  REG_IME = ime;
}

void orbit_play(enum orbit_sound sound) {
  // 保存和写入复用出击声的冲击段。按操作选取播放范围，缓存仍以完整素材为单位。
  static const uint16_t ends[] = {0,864,1888,3424,4928,8256,MenuBytes,MenuBytes+LaunchBytes};
  unsigned index = sound==OrbitCommit ? OrbitLaunch : sound;
  const uint32_t *clip = xmb_sound_asset + ends[index]/4;
  unsigned size = ends[index+1]-ends[index];
  uint16_t ime = REG_IME;
  REG_IME = 0;
  xmb_audio_stop();
  REG_IF = XMB_AUDIO_IRQ;
  if (clip != xmb_loaded_clip) {
    set_supercard_mode(MAPPED_SDRAM, true, false);
    dma_memcpy32(samples, clip, size/4);
    set_supercard_mode(MAPPED_SDRAM, true, true);
    xmb_loaded_clip = clip;
  }

  if (sound==OrbitCommit)
    orbit_pcm(samples+ThrustOffset/4,LaunchBytes-ThrustOffset);
  else
    orbit_pcm(samples,sound==OrbitLaunch ? ThrustOffset : size);
  REG_IME = ime;
}
