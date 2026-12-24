// The short sound when charging starts: one tune for each theme, computed note by note.
#pragma once
namespace chime {
constexpr int kRate = 16000, kTunes = 10;  // same order as theme::Id
int length(int tune);           // samples
float sample(int tune, int i);  // -1..1
}
