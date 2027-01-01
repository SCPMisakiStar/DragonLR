// The setup's own installer for a release folder (native.cpp). It works on a thread and reports in the event lines
// of install.py.
#ifndef PORT_SETUP_NATIVE_H
#define PORT_SETUP_NATIVE_H
#include <string>

// root: the folder with bt3 and bt3.dat, ends in '/'. iso: the USA disc image (empty: the game is set up already);
// eu: the European one for Spanish, German, French and Italian (empty: none). Either may be left out, not both.
void Native_SetDiagnosticPath(const std::string &path);
bool Native_Start(const std::string &root, const std::string &iso, const std::string &eu, const std::string &installName = "", bool flexible = false, bool tlot = false, bool repair = false);
bool Native_Poll(std::string &line);                               // the next event line, if there is one
bool Native_Running(void);
void Native_Cancel(void);
bool Native_Join(void);                                            // at exit: cancel and wait
bool Native_Installed(const std::string &root, const std::string &installName = "");                    // the game data is unpacked already
bool Native_EuInstalled(const std::string &root);                  // the European disc's entries are there

#endif
