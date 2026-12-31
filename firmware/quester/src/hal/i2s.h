// The wires to the sound chips, for one user at a time: 16 bit, 16 kHz. Arduino's I2SClass is not used, because when it runs out of memory
// while starting it never gives the hardware back, and then there is no sound, not even the SOS signal, until a restart.
#pragma once
#include <driver/i2s_std.h>
#include "codec.h"
namespace codec {
class Wires {
 public:
  ~Wires() { end(); }
  Wires() = default;
  Wires(const Wires&) = delete;
  Wires& operator=(const Wires&) = delete;
  bool speaker(int blocks = 6) { return begin(false, blocks); }  // blocks of 15 ms that are ready in advance. Takes pairs of samples: left, right
  bool mic() { return begin(true, 6); }                          // gives single samples: the left microphone
  bool write(const void* d, size_t n) { size_t k = 0; return i2s_channel_write(ch_, d, n, &k, 1000) == ESP_OK && k == n; }
  size_t read(void* d, size_t n) { size_t k = 0; const auto e = i2s_channel_read(ch_, d, n, &k, 1000); return e == ESP_OK || e == ESP_ERR_TIMEOUT ? k : 0; }  // bytes
  void end() {
    if (!ch_) return;
    if (on_) i2s_channel_disable(ch_);
    i2s_del_channel(ch_);
    ch_ = nullptr; on_ = false;
  }

 private:
  bool begin(bool in, int blocks) {
    end();
    i2s_chan_config_t c = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    c.dma_desc_num = blocks; c.dma_frame_num = 240; c.auto_clear = true;
    i2s_std_config_t k = {.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000), .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
                          .gpio_cfg = {.mclk = (gpio_num_t)kMclk, .bclk = (gpio_num_t)kBclk, .ws = (gpio_num_t)kWs, .dout = in ? I2S_GPIO_UNUSED : (gpio_num_t)kDout, .din = in ? (gpio_num_t)kDin : I2S_GPIO_UNUSED, .invert_flags = {}}};
    if (in) { k.slot_cfg.slot_mode = I2S_SLOT_MODE_MONO; k.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT; }
    if (i2s_new_channel(&c, in ? nullptr : &ch_, in ? &ch_ : nullptr) != ESP_OK) { ch_ = nullptr; return false; }
    on_ = i2s_channel_init_std_mode(ch_, &k) == ESP_OK && i2s_channel_enable(ch_) == ESP_OK;
    if (!on_) end();
    return on_;
  }
  i2s_chan_handle_t ch_ = nullptr;
  bool on_ = false;
};
}  // namespace codec
