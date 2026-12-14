#include <stdint.h>
#include "common.h"
#include "gbahw.h"
#include "supercard_driver.h"

#define AUDIO_REG(offset) (*(volatile uint16_t *)(0x04000000 + (offset)))

enum {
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
  ClipEnd = 1600,   // 播放约 24 毫秒，音效结束后由零样本补齐。
  ClipWords = 688,  // 保持音效资源的槽位布局。
  FifoWords = 4,
};

static const uint32_t *xmb_sound_asset, *xmb_loaded_clip;
static uint32_t xmb_sound_buffer[ClipWords] __attribute__((section(".sbss")));
static uint16_t xmb_original_bias;

void xmb_audio_init(const void *asset) {
  xmb_sound_asset = asset;
  xmb_loaded_clip = NULL;
  xmb_original_bias = AUDIO_REG(SoundBias);
  AUDIO_REG(SoundBias) = (xmb_original_bias & ~PwmRateMask) | PwmRate65536;
  AUDIO_REG(SoundEnable) = 0x80;
  // 菜单内保持采样时钟连续，切换音效只重置 FIFO 和结束计数。
  AUDIO_REG(SampleTimerData) = (uint16_t)-256;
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

void xmb_audio_play(bool back) {
  const uint32_t *clip = xmb_sound_asset + (back ? ClipWords : 0);
  uint16_t ime = REG_IME;
  REG_IME = 0;
  xmb_audio_stop();
  REG_IF = XMB_AUDIO_IRQ;
  if (clip != xmb_loaded_clip) {
    set_supercard_mode(MAPPED_SDRAM, true, false);
    dma_memcpy32(xmb_sound_buffer, clip, ClipWords);
    set_supercard_mode(MAPPED_SDRAM, true, true);
    xmb_loaded_clip = clip;
  }

  for (unsigned i = 0; i < FifoWords; ++i)
    *(volatile uint32_t*)FifoA = xmb_sound_buffer[i];

  DMA_SAD(1) = (uintptr_t)(xmb_sound_buffer + FifoWords);
  DMA_DAD(1) = FifoA;
  DMA_CTL(1) = (uint32_t)(DMA_ENABLE | DMA_TRANSFER32 | DMA_DST_FIXED | DmaRepeat | DmaFifo) << 16;
  AUDIO_REG(EndTimerData) = (uint16_t)-ClipEnd;
  REG_IE |= XMB_AUDIO_IRQ;
  AUDIO_REG(EndTimerControl) = TimerEnable | TimerIRQ | TimerCascade;
  AUDIO_REG(SoundMix) = FifoAStereo | FifoAFullVolume;
  REG_IME = ime;
}
