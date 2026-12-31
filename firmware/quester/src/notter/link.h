// Notter's commands from the Mac app. On the cable each comes as "notter <command>" through src/app/console, on Wi-Fi without the prefix and
// encrypted (secure.h), through air. They are answered by a task of its own,
// so that a long transfer does not stop the screen. The task only exists while the Mac app is there. The protocol: docs/protocol.md in the Notter project.
#pragma once
#include <string>
namespace notter::link {
bool run(const std::string& command);  // false when it could not start. Until busy() ends, the serial port belongs to the command
bool busy();
bool serve(int socket, const std::string& key);  // a connection from Wi-Fi, which is closed at the end. false: not taken. The cable goes first
bool serving();
void hangUp();                         // ends that connection soon
bool cabled();                         // the Mac app is there, on the cable
int sending();                         // percent of the note being sent, or -1
void loop();                           // main task: does what the commands may not do themselves
}
