// Notter's commands from the Mac app, on the cable. Each comes as "notter <command>" through src/app/console, and is answered by a task of its own,
// so that a long transfer does not stop the screen. The task only exists while the Mac app is there. The protocol: docs/protocol.md in the Notter project.
#pragma once
#include <string>
namespace notter::link {
bool run(const std::string& command);  // false when it could not start. Until busy() ends, the serial port belongs to the command
bool busy();
int sending();                         // percent of the note being sent, or -1
void loop();                           // main task: does what the commands may not do themselves
}
