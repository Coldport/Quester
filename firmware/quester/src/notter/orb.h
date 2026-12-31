// The assistant's picture, drawn in the style of Quester's theme: a campfire, a compass rose, a rev counter, a neon sun and so on. It rests,
// listens, thinks and speaks, and follows the voice. Knows nothing of LVGL: it fills a square of RGB565 pixels, so it can be looked at on a laptop.
#pragma once
#include <cstdint>
namespace notter::orb {
enum Mood { Rest, Listen, Think, Speak, Trouble };
bool begin(int side, int theme, uint32_t back);  // back: the color behind it. false when there is no memory
void end();                                      // gives the memory back
const uint16_t* pixels();
void step(float seconds, Mood m, float level);   // level: 0..1, of the voice. Draws the next picture
uint32_t color();                                // the main color now
float turn();                                    // how far it has turned, for what moves around it
}
