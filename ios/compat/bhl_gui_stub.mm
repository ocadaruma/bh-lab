// No-op stand-ins for the Cocoa gui* symbols that bhl_plugin.cpp links
// against. They exist so the shared core compiles on iOS before the UIKit
// port (ui/BhLabUIView.mm) takes over. Delete this file when the port lands.
#include "bhl_gui.h"

namespace bhl
{

void *guiCreate(GuiState *state)
{
  (void)state;
  return nullptr;  // No view on iOS yet; hosts fall back to parameter UI.
}
void guiDestroy(void *view) { (void)view; }
void guiSetParent(void *view, void *parent) { (void)view; (void)parent; }
void guiShow(void *view) { (void)view; }
void guiHide(void *view) { (void)view; }
void guiPreferredSize(const GuiState *state, uint32_t *width, uint32_t *height)
{
  (void)state;
  *width = 480;
  *height = 270;
}

}  // namespace bhl
