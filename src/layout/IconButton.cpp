/*
 * Copyright 2026, Johan Wagenheim
 * All rights reserved. Distributed under the terms of the MIT license.
 */

#include "IconButton.h"

#include <Application.h>
#include <File.h>
#include <IconUtils.h>
#include <Resources.h>
#include <Roster.h>

IconButton::IconButton(const char* name, const char* iconResource,
    BMessage* message)
    :
    BButton(name, "", message),
    fIcon(nullptr),
	fMouseOver(false)
{
    SetExplicitMinSize(BSize(28, 28));
    SetExplicitMaxSize(BSize(28, 28));

    SetIcon(iconResource);
}


IconButton::~IconButton()
{
    delete fIcon;
}


void
IconButton::MouseMoved(BPoint point, uint32 transit,
    const BMessage* message)
{
    BButton::MouseMoved(point, transit, message);

    bool mouseOver = Bounds().Contains(point);

    if (mouseOver != fMouseOver) {
        fMouseOver = mouseOver;
        Invalidate();
    }
}


void
IconButton::SetIcon(const char* iconResource)
{
    BBitmap* icon = _LoadIcon(iconResource);
    if (icon == nullptr)
        return;

    delete fIcon;
    fIcon = icon;

    Invalidate();
}


void
IconButton::Draw(BRect updateRect)
{
    if (fMouseOver || Value() == B_CONTROL_ON)
        BButton::Draw(updateRect);
    else {
        // Draw only the background, without the button border.
        SetHighColor(Parent()->ViewColor());
        FillRect(updateRect);
    }

    if (fIcon == NULL)
        return;

    BRect bounds = Bounds();
    BRect iconBounds = fIcon->Bounds();

    BPoint position(
        (bounds.Width() - iconBounds.Width()) / 2,
        (bounds.Height() - iconBounds.Height()) / 2
    );

    SetDrawingMode(B_OP_ALPHA);
	SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);

	if (!IsEnabled())
		SetHighColor(0, 0, 0, 100);
	else
		SetHighColor(255, 255, 255, 255);

	DrawBitmap(fIcon, position);
}


BBitmap*
IconButton::_LoadIcon(const char* resourceName)
{
    app_info info;

    if (be_app->GetAppInfo(&info) != B_OK)
        return nullptr;

    BFile file(&info.ref, B_READ_ONLY);
    if (file.InitCheck() != B_OK)
        return nullptr;

    BResources resources(&file);

    size_t size = 0;
    const void* data = resources.LoadResource(
        B_VECTOR_ICON_TYPE, resourceName, &size);

    if (data == nullptr)
        return nullptr;

    BBitmap* icon = new BBitmap(
        BRect(0, 0, 23, 23), B_RGBA32);

    if (icon->InitCheck() != B_OK) {
        delete icon;
        return nullptr;
    }

    if (BIconUtils::GetVectorIcon(
            static_cast<const uint8*>(data), size, icon) != B_OK) {
        delete icon;
        return nullptr;
    }

    return icon;
}