#pragma once

// Teaches Qt the Mac's names for the PDF and SVG a copied chart carries. Without it they reach
// the pasteboard under a name of Qt's own that no other application looks for. Call once, after
// the application is made.
namespace PasteboardMac {
void registerTypes();
}
