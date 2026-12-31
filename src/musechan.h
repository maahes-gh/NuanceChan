// MuseChan is usually installed over MuseScore Studio, under the name of its program.
#pragma once
#include <QString>

struct MuseChan {
    QString program;    // opens .msczchan files, or empty
    bool found = false; // it is certain, so there is no need to ask
};

// Looks where the files are registered and where MuseScore is installed. This reads
// large programs and must not run in the thread of the window.
MuseChan findMuseChan();
