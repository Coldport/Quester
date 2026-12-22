// USB link to the laptop app, plus test commands (see tools/qctl.c).
#pragma once
namespace console {
void loop();
int receiving();  // percent of the file arriving over USB, or -1
}
