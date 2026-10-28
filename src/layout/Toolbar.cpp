/*
 * Copyright 2026, Johan Wagenheim
 * All rights reserved. Distributed under the terms of the MIT license.
 */

#include "Toolbar.h"

#include "Constants.h"

#include <Application.h>
#include <Button.h>
#include <Catalog.h>
#include <File.h>
#include <IconUtils.h>
#include <InterfaceDefs.h>
#include <Message.h>
#include <Resources.h>
#include <Roster.h>
#include <SpaceLayoutItem.h>

#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "Toolbar"


static void
AddSpacing(BToolBar* toolbar)
{
	toolbar->GroupLayout()->AddItem(
		BSpaceLayoutItem::CreateHorizontalStrut(B_USE_HALF_ITEM_SPACING));
	toolbar->AddSeparator();
	toolbar->GroupLayout()->AddItem(
		BSpaceLayoutItem::CreateHorizontalStrut(B_USE_HALF_ITEM_SPACING));
}


BToolBar*
CreateToolbar(BHandler* target)
{
	BToolBar* toolbar = new BToolBar(B_HORIZONTAL);

	// Request actions
	toolbar->AddAction(M_SEND_REQUEST, target, ResourceToBitmap("SEND_ICON"),
		B_TRANSLATE("Send request"));
	toolbar->AddAction(M_NEW_REQUEST, target, ResourceToBitmap("NEW_REQUEST_ICON"),
		B_TRANSLATE("New request"));
	toolbar->AddAction(M_CLEAR_RESPONSE, target, ResourceToBitmap("CLEAR_RESPONSE_ICON"),
		B_TRANSLATE("Clear response"));

	AddSpacing(toolbar);

	// Collections
	toolbar->AddAction(M_NEW_COLLECTION, target, ResourceToBitmap("COLLECTION_NEW_ICON"),
		B_TRANSLATE("New collection"));
	toolbar->AddAction(M_DELETE_COLLECTION, target, ResourceToBitmap("COLLECTION_DELETE_ICON"),
		B_TRANSLATE("Delete selected collection"));
	toolbar->AddAction(M_IMPORT_COLLECTION, target, ResourceToBitmap("COLLECTION_IMPORT_ICON"),
		B_TRANSLATE("Import collection"));
	toolbar->AddAction(M_EXPORT_COLLECTION, target, ResourceToBitmap("COLLECTION_EXPORT_ICON"),
		B_TRANSLATE("Export collection"));
	toolbar->AddAction(M_SAVE_TO_COLLECTION, target, ResourceToBitmap("COLLECTION_ADD_ICON"),
		B_TRANSLATE("Add request to collection"));

	AddSpacing(toolbar);

	// History
	toolbar->AddAction(M_CLEAR_HISTORY, target, ResourceToBitmap("CLEAR_HISTORY_ICON"),
		B_TRANSLATE("Clear history"));

	AddSpacing(toolbar);

	// Response actions
	toolbar->AddAction(M_COPY_RESPONSE_BODY, target, ResourceToBitmap("COPY_ICON"),
		B_TRANSLATE("Copy response to clipboard"));
	toolbar->AddAction(M_SAVE_RESPONSE_BODY, target, ResourceToBitmap("SAVE_ICON"),
		B_TRANSLATE("Save response"));
	toolbar->AddAction(M_OPEN_WITH, target, ResourceToBitmap("OPEN_ICON"),
		B_TRANSLATE("Open response with" B_UTF8_ELLIPSIS));
	toolbar->AddAction(M_TOGGLE_PRETTIFY, target, ResourceToBitmap("PRETTIFY_ICON"),
		B_TRANSLATE("Prettify response"));

	AddSpacing(toolbar);

	toolbar->AddGlue();

	toolbar->AddAction(M_TOGGLE_PREVIEW, target, ResourceToBitmap("PREVIEW_ICON"),
		B_TRANSLATE("Toggle preview"));
	toolbar->AddAction(M_TOGGLE_SIDEBAR, target, ResourceToBitmap("SIDEBAR_ICON"),
		B_TRANSLATE("Toggle sidebar"));
	toolbar->AddAction(M_SHOW_SETTINGS, target, ResourceToBitmap("SETTINGS_ICON"),
		B_TRANSLATE("Show settings"));
	toolbar->AddAction(M_SHOW_HELP, target, ResourceToBitmap("HELP_ICON"),
		B_TRANSLATE("Show help"));

	if (BButton* button = toolbar->FindButton(M_TOGGLE_PREVIEW))
		button->SetBehavior(BButton::B_TOGGLE_BEHAVIOR);

	if (BButton* button = toolbar->FindButton(M_TOGGLE_SIDEBAR))
		button->SetBehavior(BButton::B_TOGGLE_BEHAVIOR);

	// Set initial states
	toolbar->SetActionEnabled(M_CLEAR_RESPONSE, false);
	toolbar->SetActionEnabled(M_COPY_RESPONSE_BODY, false);
	toolbar->SetActionEnabled(M_SAVE_RESPONSE_BODY, false);
	toolbar->SetActionEnabled(M_OPEN_WITH, false);
	toolbar->SetActionEnabled(M_TOGGLE_PRETTIFY, false);
	toolbar->SetActionEnabled(M_DELETE_COLLECTION, false);
	toolbar->SetActionEnabled(M_EXPORT_COLLECTION, false);

	toolbar->SetActionEnabled(M_CLEAR_HISTORY, false);

	return toolbar;
}


BBitmap*
ResourceToBitmap(const char* resourceName)
{
	app_info info;

	if (be_app->GetAppInfo(&info) != B_OK)
		return NULL;

	BFile file(&info.ref, B_READ_ONLY);

	if (file.InitCheck() != B_OK)
		return NULL;

	BResources resources(&file);

	size_t size = 0;

	const void* data = resources.LoadResource(B_VECTOR_ICON_TYPE, resourceName, &size);

	if (data == NULL)
		return NULL;

	BBitmap* icon = new BBitmap(BRect(0, 0, 23, 23), B_RGBA32);

	if (icon->InitCheck() != B_OK) {
		delete icon;
		return NULL;
	}

	if (BIconUtils::GetVectorIcon(static_cast<const uint8*>(data), size, icon) != B_OK) {
		delete icon;
		return NULL;
	}

	return icon;
}


void
UpdateToolbarRequestState(BToolBar* toolbar, bool running)
{
	BButton* button = toolbar->FindButton(M_SEND_REQUEST);
	if (button == NULL)
		return;

	button->SetToolTip(running ? B_TRANSLATE("Cancel request") : B_TRANSLATE("Send request"));
	BBitmap* icon = ResourceToBitmap(running ? "CANCEL_ICON" : "SEND_ICON");
	if (icon != NULL) {
		button->SetIcon(icon);
		delete icon;
	}
}
