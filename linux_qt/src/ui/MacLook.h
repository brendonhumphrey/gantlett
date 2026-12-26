#pragma once

class QApplication;

// What Qt's own Mac style leaves short of a Mac app's look. Call before any window is made.
namespace MacLook {
void apply(QApplication &app);
}
