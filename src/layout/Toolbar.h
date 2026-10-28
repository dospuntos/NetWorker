/*
 * Copyright 2026, Johan Wagenheim
 * All rights reserved. Distributed under the terms of the MIT license.
 */
#ifndef TOOLBAR_H
#define TOOLBAR_H

#include <Bitmap.h>
#include <Handler.h>
#include <private/shared/ToolBar.h>

BToolBar* CreateToolbar(BHandler* target);
BBitmap* ResourceToBitmap(const char* resourceName);
void UpdateToolbarRequestState(BToolBar* toolbar, bool running);

#endif // TOOLBAR_H
