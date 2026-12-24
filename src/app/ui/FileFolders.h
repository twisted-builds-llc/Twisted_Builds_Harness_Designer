// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The folders the file dialogs start in (#23): where the user last saved or opened, instead
// of the same default every time.

#include <QString>

namespace tbh::app::fileFolders {

// Where to offer an export (PDF, CSV) of the harness saved at `harnessPath` (empty = not
// saved yet): the folder its last export went to, else the harness's own folder. An unsaved
// harness starts in the folder of the last export of any harness, else the home folder. A
// remembered folder that is gone (a USB stick, a network drive) is passed over.
QString exportFolder(const QString &harnessPath);
// Remembers that an export of `harnessPath` was saved in `folder`.
void rememberExport(const QString &harnessPath, const QString &folder);

// Where to open a harness, or save one that has no file yet: the folder of the last harness
// opened or saved, else the documents folder.
QString harnessFolder();
void rememberHarness(const QString &harnessPath);

// Where to choose a picture for a library part: the folder of the last one, else the pictures folder.
QString pictureFolder();
void rememberPicture(const QString &path);

} // namespace tbh::app::fileFolders
