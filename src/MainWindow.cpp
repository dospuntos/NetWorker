/*
 * Copyright 2026, Johan Wagenheim
 * All rights reserved. Distributed under the terms of the MIT license.
 */

#include "MainWindow.h"
#include "Collection.h"
#include "CollectionExporter.h"
#include "CollectionImporter.h"
#include "Constants.h"
#include "HistoryItem.h"
#include "RenameWindow.h"
#include "ResponseFileManager.h"
#include "IconButton.h"

#include <FilePanel.h>
#include <RadioButton.h>

#include <Alert.h>
#include <Application.h>
#include <private/shared/BitmapButton.h>
#include <Button.h>
#include <CardLayout.h>
#include <Catalog.h>
#include <CheckBox.h>
#include <Clipboard.h>
#include <Directory.h>
#include <ErrorsExt.h>
#include <ExclusiveBorrow.h>
#include <File.h>
#include <FindDirectory.h>
#include <Font.h>
#include <GroupView.h>
#include <HttpFields.h>
#include <HttpRequest.h>
#include <HttpResult.h>
#include <HttpSession.h>
#include <IconUtils.h>
#include <InterfaceDefs.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <Messenger.h>
#include <NetServicesDefs.h>
#include <PopUpMenu.h>
#include <Resources.h>
#include <Roster.h>
#include <ScrollView.h>
#include <SeparatorView.h>
#include <SplitView.h>
#include <StringView.h>
#include <SupportDefs.h>
#include <TextControl.h>
#include <Url.h>
#include <nlohmann/json.hpp>
#include <string>

using BPrivate::Network::BHttpFields;
using BPrivate::Network::BHttpMethod;
using BPrivate::Network::BHttpRequest;
using BPrivate::Network::BHttpResult;
using BPrivate::Network::BHttpSession;

#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "MainView"

static const char* kMethods[]
	= {"GET", "HEAD", "POST", "PUT", "PATCH", "DELETE", "OPTIONS", "QUERY", nullptr};

namespace {

class PreviewTabView : public BTabView {
	public:
		PreviewTabView(const char* name) : BTabView(name) {}

		void Select(int32 index) override
		{
			BTabView::Select(index);
			if (Window())
				Window()->PostMessage(M_UPDATE_PREVIEW);
		}
};


class HistoryListView : public BListView {
public:
    HistoryListView(const char* name)
        : BListView(name, B_MULTIPLE_SELECTION_LIST) {}

    void MouseDown(BPoint where) override
    {
        BMessage* msg = Window()->CurrentMessage();
        int32 buttons = msg->GetInt32("buttons", 0);

        if (buttons & B_SECONDARY_MOUSE_BUTTON) {
            int32 index = IndexOf(where);
            if (index >= 0) {
                if (!IsItemSelected(index)) {
                    DeselectAll();
                    Select(index);
                }

                BPopUpMenu* menu = new BPopUpMenu("historyContext", false, false);
                menu->AddItem(new BMenuItem("Load", new BMessage(M_SELECT_HISTORY)));
				menu->AddItem(new BMenuItem("Rename" B_UTF8_ELLIPSIS, new BMessage(M_SHOW_RENAME_DIALOG)));
				menu->AddItem(new BMenuItem("Copy URL", new BMessage(M_COPY_HISTORY_URL)));
				menu->AddSeparatorItem();
				menu->AddItem(new BMenuItem("Save to collection" B_UTF8_ELLIPSIS, new BMessage(M_SAVE_TO_COLLECTION)));
				menu->AddSeparatorItem();
                menu->AddItem(new BMenuItem("Delete", new BMessage(M_DELETE_HISTORY_ITEM)));
                menu->SetTargetForItems(Window());

                ConvertToScreen(&where);
                menu->Go(where, true, true, true);
            }
            return;
        }

        BListView::MouseDown(where);
    }
};


class CollectionListView : public BListView {
public:
    CollectionListView(const char* name)
        : BListView(name, B_SINGLE_SELECTION_LIST) {}

    void MouseDown(BPoint where) override
    {
        BMessage* msg = Window()->CurrentMessage();
        int32 buttons = msg->GetInt32("buttons", 0);

        if (buttons & B_SECONDARY_MOUSE_BUTTON) {
            int32 index = IndexOf(where);
            if (index >= 0) {
                Select(index);

                BPopUpMenu* menu = new BPopUpMenu("collectionItemContext", false, false);
                menu->AddItem(new BMenuItem("Load", new BMessage(M_LOAD_COLLECTION_ITEM)));
                menu->AddItem(new BMenuItem("Rename" B_UTF8_ELLIPSIS,
                    new BMessage(M_SHOW_RENAME_COLLECTION_ITEM)));
				menu->AddItem(new BMenuItem("Copy URL", new BMessage(M_COPY_COLLECTION_URL)));
                menu->AddSeparatorItem();
                menu->AddItem(new BMenuItem("Delete", new BMessage(M_DELETE_COLLECTION_ITEM)));
                menu->SetTargetForItems(Window());

                ConvertToScreen(&where);
                menu->Go(where, true, true, true);
            }
            return;
        }

        BListView::MouseDown(where);
    }
};

static BBitmap*
ResourceToBitmap(const char* resourceName)
{
    app_info info;

    if (be_app->GetAppInfo(&info) != B_OK)
        return nullptr;

    BFile file(&info.ref, B_READ_ONLY);
    if (file.InitCheck() != B_OK)
        return nullptr;

    BResources resources(&file);

    size_t size = 0;
    const void* data = resources.LoadResource(B_VECTOR_ICON_TYPE, resourceName, &size);

    if (data == nullptr)
        return nullptr;

    BBitmap* icon = new BBitmap(BRect(0, 0, 23, 23), B_RGBA32);

    if (icon->InitCheck() != B_OK
        || BIconUtils::GetVectorIcon(static_cast<const uint8*>(data), size, icon) != B_OK) {
        delete icon;
        return nullptr;
    }

    return icon;
};

} // namespace


MainWindow::MainWindow()
	:
	BWindow(BRect(100, 100, 900, 660), kApplicationName, B_TITLED_WINDOW,
		B_AUTO_UPDATE_SIZE_LIMITS | B_QUIT_ON_WINDOW_CLOSE),
	fSession(BHttpSession()),
	fActiveCollectionIndex(-1),
	fExportFilePanel(nullptr),
	fImportFilePanel(nullptr),
	fSaveResponseFilePanel(nullptr),
	fPendingExportCollection(nullptr)
{
	fAppSettings = new AppSettings();
	fAppSettings->Load();

	fMenuBar = new MenuBar();
	_BuildLayout();

	// Load and restore settings
	BMessage settings;
	if (_LoadSettings(settings) == B_OK)
		_RestoreValues(settings);

	_LoadCollectionsIndex();
	_RefreshCollectionMenu();
	_RefreshCollectionItemList();
	_ApplyDefaultUserAgent();

	_UpdateActions();
}


MainWindow::~MainWindow()
{
	if (fCurrentResult.has_value())
		fSession.Cancel(fCurrentResult.value());

	_SaveSettings();

	if (fSettingsWindow != nullptr)
		fSettingsWindow->PostMessage(B_QUIT_REQUESTED);

	delete fAuthPanel;
	delete fBodyPanel;
	delete fQueryParamsEditor;
	delete fHeadersPanel;
	delete fAppSettings;
	delete fExportFilePanel;
	delete fImportFilePanel;
	delete fSaveResponseFilePanel;
}


void
MainWindow::MessageReceived(BMessage* message)
{
	using namespace BPrivate::Network::UrlEvent;
	using namespace BPrivate::Network::UrlEventData;

	switch (message->what) {

		case B_CUT:
		case B_COPY:
		case B_PASTE:
		case B_UNDO:
		case B_SELECT_ALL:
		{
			BView* focus = CurrentFocus();
			if (focus != nullptr)
				focus->MessageReceived(message);
			break;
		}

		case M_NEW_REQUEST:
		{
			_ClearResponse();
			RequestData data;
			_LoadRequestData(data);
			_UpdatePreview();
			_ApplyDefaultUserAgent();
			break;
		}
		case M_SEND_REQUEST:
		case M_CANCEL_REQUEST:
			if (fCurrentResult.has_value()) {
				_CancelCurrentRequest();
				_SetStatus("Request cancelled");
			} else {
				_SendRequest();
			}

			_UpdateRequestActions();
			break;

		case M_REQUEST_TIMEOUT:
		{
			if (!fCurrentResult.has_value())
				break;

			_CancelCurrentRequest();

			_SetStatus("Request timed out");
			_UpdateRequestActions();
			break;
		}

		case M_CLEAR_RESPONSE:
			_ClearResponse();
			break;

		case RequestCompleted:
		{
			_HandleRequestCompleted(message);
			break;
		}

		case HttpStatus:
		{
			using namespace BPrivate::Network::UrlEventData;
			int id = message->GetInt32(Id, -1);
			if (!fCurrentResult.has_value() || id != fCurrentResult->Identity())
				break;

			int statusCode = message->GetInt16(HttpStatusCode, 0);
			BString label;
			label << statusCode;
			fResponseStatusLabel->SetText(label.String());
			_SetStatus("Receiving response" B_UTF8_ELLIPSIS);
			break;
		}

		case M_HEADER_ADD:
			fHeadersPanel->AddCurrentFields();
			_UpdatePreview();
			break;

		case M_HEADER_REMOVE:
			fHeadersPanel->RemoveSelected();
			_UpdatePreview();
			break;

		case M_HEADER_SELECT:
			fHeadersPanel->LoadSelectedIntoFields();
			break;

		case M_FORM_PARAM_ADD:
			fBodyPanel->FormEditor()->AddCurrentFields();
			_UpdatePreview();
			break;

		case M_FORM_PARAM_REMOVE:
			fBodyPanel->FormEditor()->RemoveSelected();
			_UpdatePreview();
			break;

		case M_FORM_PARAM_SELECT:
			fBodyPanel->FormEditor()->LoadSelectedIntoFields();
			break;

		case M_QUERY_PARAM_ADD:
			fQueryParamsEditor->AddCurrentFields();
			_UpdatePreview();
			break;

		case M_QUERY_PARAM_REMOVE:
			fQueryParamsEditor->RemoveSelected();
			_UpdatePreview();
			break;

		case M_QUERY_PARAM_SELECT:
			fQueryParamsEditor->LoadSelectedIntoFields();
			break;

		case M_AUTH_TYPE_CHANGED:
		{
			fAuthPanel->UpdateVisibleCard();
			_UpdatePreview();
			break;
		}

		case M_UPDATE_PREVIEW:
		{
			BMenuItem* marked = fMethodMenu->FindMarked();
			BString method(marked ? marked->Label() : "GET");
			bool bodyAllowed = (method != "GET" && method != "HEAD");

			fBodyTabView->TabAt(2)->SetEnabled(bodyAllowed); // Body tab

			if (!bodyAllowed && fBodyTabView->Selection() == 2)
				fBodyTabView->Select(0); // jump to Params tab

			_UpdatePreview();
			break;
		}

		case M_SELECT_HISTORY:
			_HandleHistorySelection();
			break;

		case M_DELETE_HISTORY_ITEM:
			_DeleteSelectedHistoryItems();
			break;

		case M_HISTORY_SELECTION_CHANGED:
			_UpdateHistoryActions();
			break;

		case M_COPY_HISTORY_URL:
			_CopyHistoryUrl();
			break;

		case M_SHOW_RENAME_DIALOG:
			_ShowRenameHistoryDialog();
			break;

		case M_RENAME_HISTORY_ITEM:
			_RenameHistoryItem(message);
			break;

		case M_CLEAR_HISTORY:
			_ClearHistory();
			break;

		case M_SELECT_COLLECTION:
			_SelectCollection(message);
			break;

		case M_COPY_COLLECTION_URL:
			_CopyCollectionUrl();
			break;

		case M_NEW_COLLECTION:
			_ShowNewCollectionDialog();
			break;

		case M_CREATE_COLLECTION:
			_CreateCollection(message);
			break;

		case M_DELETE_COLLECTION:
			_DeleteCollection();
			break;

		case M_CONFIRM_DELETE_COLLECTION:
			_ConfirmDeleteCollection(message);
			break;

		case M_SAVE_TO_COLLECTION:
			_SaveToCollection();
			break;

		case M_LOAD_COLLECTION_ITEM:
			_LoadCollectionItem();
			break;

		case M_SHOW_RENAME_COLLECTION_ITEM:
			_ShowRenameCollectionItemDialog();
			break;

		case M_RENAME_COLLECTION_ITEM:
			_RenameCollectionItem(message);
			break;

		case M_DELETE_COLLECTION_ITEM:
			_DeleteCollectionItem();
			break;

		case M_EXPORT_COLLECTION:
			_ShowExportCollectionPanel();
			break;

		case M_EXPORT_COLLECTION_SAVE:
			_ExportCollection(message);
			break;

		case M_IMPORT_COLLECTION:
			_ShowImportCollectionPanel();
			break;

		case M_IMPORT_COLLECTION_SELECTED:
			_ImportCollection(message);
			break;

		case M_BODY_MODE_CHANGED:
			fBodyPanel->UpdateVisibleCard();
			_UpdatePreview();
			break;

		case M_SHOW_BODY_FILE_PANEL:
			fBodyPanel->ShowFilePanel(this, M_BODY_FILE_SELECTED);
			break;

		case M_BODY_FILE_SELECTED:
		{
			entry_ref ref;
			if (message->FindRef("refs", &ref) == B_OK) {
				BPath path(&ref);
				fBodyPanel->SetFilePath(path.Path());
				_UpdatePreview();
			}
			break;
		}

		case M_TOGGLE_PRETTIFY:
			fPrettifyEnabled = !fPrettifyEnabled;
			_UpdateResponseActions();
			_DisplayResponseBody();
			break;

		case M_COPY_RESPONSE_BODY:
			_CopyTextToClipboard(BString(fResponseBodyView->Text()));
			break;

		case M_SAVE_RESPONSE_BODY_PANEL:
		{
			if (fSaveResponseFilePanel == nullptr) {
				BMessenger messenger(this);
				fSaveResponseFilePanel = new BFilePanel(B_SAVE_PANEL, &messenger, nullptr, 0, false);
			}
			fSaveResponseFilePanel->SetMessage(new BMessage(M_SAVE_RESPONSE_BODY));
			fSaveResponseFilePanel->SetSaveText("response.txt");
			fSaveResponseFilePanel->Show();
			break;
		}

		case M_SAVE_RESPONSE_BODY:
		{
			entry_ref dirRef;
			BString name;
			if (message->FindRef("directory", &dirRef) != B_OK
					|| message->FindString("name", &name) != B_OK)
				break;

			BPath dirPath(&dirRef);
			BPath filePath(dirPath);
			filePath.Append(name.String());

			BFile file(filePath.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
			if (file.InitCheck() == B_OK) {
				BString text(fResponseBodyView->Text());
				file.Write(text.String(), text.Length());
				_SetStatus("Response saved");
			} else {
				_SetStatus("Failed to save response");
			}
			break;
		}

		case M_OPEN_IN_EDITOR:
		{
			entry_ref ref;
			status_t status = ResponseFileManager::CreateTextFile(fResponseBuffer->Buffer(),
				fResponseBuffer->BufferLength(), ref);

			if (status == B_OK)
				status = be_roster->Launch(&ref);

			if (status != B_OK) {
				BAlert* alert = new BAlert("Error",
					"Could not open response in text editor.",
					"OK", nullptr, nullptr, B_WIDTH_AS_USUAL,
					B_STOP_ALERT);
				alert->Go();
			}

			break;
		}

		case M_OPEN_IN_BROWSER:
		{
			entry_ref ref;
			status_t status = ResponseFileManager::CreateFile(fResponseBuffer->Buffer(),
				fResponseBuffer->BufferLength(), fContentType, ref);

			if (status == B_OK) {
				entry_ref browserRef;

				// Find the preferred application for HTML files
				status = be_roster->FindApp("text/html", &browserRef);

				if (status == B_OK) {
					BMessage refsMessage(B_REFS_RECEIVED);
					refsMessage.AddRef("refs", &ref);

					status = be_roster->Launch(&browserRef, &refsMessage);
				}
			}

			if (status != B_OK) {
				BAlert* alert = new BAlert("Error",
					"Could not open response in browser.",
					"OK", nullptr, nullptr, B_WIDTH_AS_USUAL,
					B_STOP_ALERT);
				alert->Go();
			}

			break;
		}

		case M_OPEN_WITH:
		{
			entry_ref ref;

			status_t status = ResponseFileManager::CreateFile(fResponseBuffer->Buffer(),
				fResponseBuffer->BufferLength(), fContentType, ref);

			if (status == B_OK) {
				BMessenger tracker("application/x-vnd.Be-TRAK");

				if (tracker.IsValid()) {
					BMessage message(B_REFS_RECEIVED);
					message.AddRef("refs", &ref);
					message.AddInt32("launchUsingSelector", 0);

					status = tracker.SendMessage(&message);
				} else {
					status = B_ERROR;
				}
			}

			if (status != B_OK) {
				BAlert* alert = new BAlert("Error",
					"Could not open the application selector.",
					"OK", nullptr, nullptr, B_WIDTH_AS_USUAL,
					B_STOP_ALERT);
				alert->Go();
			}

			break;
		}

		case M_NOT_IMPLEMENTED:
		{
			BAlert* alert = new BAlert("Coming Soon",
				"This feature is planned but has not been implemented yet.", "OK", nullptr, nullptr,
				B_WIDTH_AS_USUAL, B_OFFSET_SPACING, B_INFO_ALERT);
			alert->SetShortcut(0, B_ESCAPE);
			alert->Go();
			break;
		}

		case M_TOGGLE_PREVIEW:
		{
			bool visible = fRequestAreaSplit->GetLayout()->ItemAt(1)->IsVisible();

			fRequestAreaSplit->SetItemCollapsed(1, visible);

			_UpdateViewActions();
			break;
		}

		case M_TOGGLE_SIDEBAR:
		{
			bool visible = fOuterSplit->GetLayout()->ItemAt(1)->IsVisible();

			fOuterSplit->SetItemCollapsed(1, visible);

			_UpdateViewActions();
			break;
		}

		case M_RESET_LAYOUT:
		{
			fOuterSplit->SetItemCollapsed(1, false);
			fRequestAreaSplit->SetItemCollapsed(1, true);

			_UpdateViewActions();
			break;
		}

		case M_OPEN_RESPONSE_MENU:
		{
			BPopUpMenu* menu = new BPopUpMenu("Open response", false, false);

			BMenuItem* browserItem = new BMenuItem("Open in browser",
			new BMessage(M_OPEN_IN_BROWSER));

			BMenuItem* editorItem = new BMenuItem("Open in text editor",
				new BMessage(M_OPEN_IN_EDITOR));

			BMenuItem* openWithItem = new BMenuItem("Open with" B_UTF8_ELLIPSIS,
				new BMessage(M_OPEN_WITH));

			menu->AddItem(browserItem);
			menu->AddItem(editorItem);
			menu->AddItem(openWithItem);

			menu->SetTargetForItems(this);

			bool hasBody = fResponseBuffer.HasValue()
				&& fResponseBuffer->BufferLength() > 0;

			bool isText = hasBody && _IsTextResponse();

			browserItem->SetEnabled(hasBody);
			editorItem->SetEnabled(isText);
			openWithItem->SetEnabled(hasBody);

			BView* button = FindView("openResponse");
			if (button != nullptr) {
				BPoint point = button->ConvertToScreen(BPoint(0, button->Bounds().bottom + 1));

				menu->Go(point, true, false, false);
			}

			delete menu;
			break;
		}

		case M_SHOW_SETTINGS:
		{
			if (fSettingsWindow == nullptr) {
				fSettingsWindow = new SettingsWindow(fAppSettings, BMessenger(this));
				fSettingsWindow->CenterIn(Frame());
			}
			fSettingsWindow->Show();
			if (fSettingsWindow->IsHidden() == false)
				fSettingsWindow->Activate();
			break;
		}

		case M_SETTINGS_APPLIED:
			_ApplySettings();
			break;

		case M_SETTINGS_WINDOW_CLOSED:
			fSettingsWindow = nullptr;
			break;

		case B_ABOUT_REQUESTED:
			be_app->AboutRequested();
			break;
		case M_REPORT_A_BUG:
		{
			std::string uri = "https://github.com/dospuntos/NetWorker/issues/";
			BUrl url = uri.c_str();
			url.OpenWithPreferredApplication();
			break;
		}

		default:
			BWindow::MessageReceived(message);
			break;
	}
}


bool
MainWindow::QuitRequested()
{
	be_app->PostMessage(B_QUIT_REQUESTED);
	return true;
}

// Layout
void
MainWindow::_BuildLayout()
{
	BView* requestArea = _BuildRequestPanel();
	BView* responsePanel = _BuildResponsePanel();
	BView* historyPanel = _BuildHistoryPanel();
	BView* collectionsPanel = _BuildCollectionPanel();

	fSplitView = new BSplitView(B_VERTICAL, B_USE_SMALL_SPACING);
	fSplitView->AddChild(requestArea, 0.5f);
	fSplitView->AddChild(responsePanel, 0.5f);

	// Sidebar: History / Collections tabs
	fSidebarTabs = new BTabView("sidebarTabs");
	fSidebarTabs->AddTab(historyPanel);
	fSidebarTabs->TabAt(0)->SetLabel("History");
	fSidebarTabs->AddTab(collectionsPanel);
	fSidebarTabs->TabAt(1)->SetLabel("Collections");

	fOuterSplit = new BSplitView(B_HORIZONTAL, B_USE_SMALL_SPACING);
	fOuterSplit->AddChild(fSplitView, 0.8f);
	fOuterSplit->AddChild(fSidebarTabs, 0.2f);

	BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
		.Add(fMenuBar)
		.Add(fOuterSplit)
		.Add(_BuildStatusBar(), 0.0f)
		.End();
	_UpdateHistoryActions();
	_UpdatePreview();
	_RefreshCollectionMenu();
}


BView*
MainWindow::_BuildRequestPanel()
{
	// Method menu
	fMethodMenu = new BPopUpMenu("GET");
	for (int i = 0; kMethods[i] != nullptr; ++i)
		fMethodMenu->AddItem(new BMenuItem(kMethods[i], new BMessage(M_UPDATE_PREVIEW)));
	fMethodMenu->ItemAt(0)->SetMarked(true);

	fMethodField = new BMenuField("method", nullptr, fMethodMenu);
	fMethodField->SetExplicitMinSize(BSize(120, B_SIZE_UNSET));
	fMethodField->SetExplicitMaxSize(BSize(120, B_SIZE_UNSET));

	// URL bar
	fUrlField = new BTextControl("url", nullptr, "", nullptr);
	fUrlField->SetModificationMessage(new BMessage(M_UPDATE_PREVIEW));
	fUrlField->SetText("https://httpbin.org/get");

	// Toolbar
	fRequestToolbar = new BToolBar(B_HORIZONTAL);

	fRequestToolbar->AddAction(M_SEND_REQUEST, this, ResourceToBitmap("SEND_ICON"), B_TRANSLATE("Send request"));
	fRequestToolbar->AddAction(M_CANCEL_REQUEST, this, ResourceToBitmap("CANCEL_ICON"), B_TRANSLATE("Cancel request"));
	fRequestToolbar->SetActionVisible(M_CANCEL_REQUEST, false);
	fRequestToolbar->AddAction(M_NEW_REQUEST, this, ResourceToBitmap("NEW_REQUEST_ICON"), B_TRANSLATE("New request"));
	fRequestToolbar->AddAction(M_SAVE_TO_COLLECTION, this, ResourceToBitmap("COLLECTION_ADD_ICON"), B_TRANSLATE("Add request to collection"));

	BView* requestTopBar = BLayoutBuilder::Group<>(B_HORIZONTAL, B_USE_SMALL_SPACING)
							   .SetInsets(B_USE_WINDOW_INSETS)
							   .Add(fMethodField)
							   .Add(fUrlField)
							   .Add(fRequestToolbar)
							   .View();

	// Request tabs
	fHeadersPanel = new HeadersPanel();
	fHeadersPanel->SetTarget(this, M_HEADER_ADD, M_HEADER_REMOVE, M_HEADER_SELECT);

	fQueryParamsEditor = new KeyValueEditor("Key", "Value");
	fQueryParamsEditor->SetTarget(this, M_QUERY_PARAM_ADD, M_QUERY_PARAM_REMOVE,
		M_QUERY_PARAM_SELECT);

	fBodyPanel = new BodyPanel();
	fBodyPanel->SetTarget(this, M_BODY_MODE_CHANGED);
	fBodyPanel->FormEditor()->SetTarget(this, M_FORM_PARAM_ADD, M_FORM_PARAM_REMOVE,
		M_FORM_PARAM_SELECT);

	fAuthPanel = new AuthPanel();
	fAuthPanel->SetTarget(this, M_AUTH_TYPE_CHANGED);

	fBodyTabView = new PreviewTabView("bodyTabs");
	fBodyTabView->AddTab(fHeadersPanel->View());
	fBodyTabView->TabAt(0)->SetLabel("Headers");
	fBodyTabView->AddTab(fQueryParamsEditor->View());
	fBodyTabView->TabAt(1)->SetLabel("Params");
	fBodyTabView->AddTab(fBodyPanel->View());
	fBodyTabView->TabAt(2)->SetLabel("Body");
	fBodyTabView->AddTab(fAuthPanel->View());
	fBodyTabView->TabAt(3)->SetLabel("Authorization");

	BView* bodyPanel = BLayoutBuilder::Group<>(B_VERTICAL)
						   .SetInsets(B_USE_WINDOW_INSETS)
						   .Add(fBodyTabView)
						   .View();

	BView* previewPanel = _BuildPreviewPanel();

	fRequestAreaSplit = new BSplitView(B_HORIZONTAL, B_USE_SMALL_SPACING);
	fRequestAreaSplit->AddChild(bodyPanel, 0.7f);
	fRequestAreaSplit->AddChild(previewPanel, 0.3f);
	fRequestAreaSplit->SetItemCollapsed(1, true);

	return BLayoutBuilder::Group<>(B_VERTICAL, B_USE_SMALL_SPACING)
		.Add(requestTopBar)
		.Add(fRequestAreaSplit)
		.View();
}


BView*
MainWindow::_BuildPreviewPanel()
{
	fPreviewPanel = new BTextView("previewPanel");
	fPreviewPanel->MakeEditable(false);

	BStringView* previewLabel = new BStringView("previewLabel", "Request preview");
	previewLabel->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));

	fPreviewPanelScroll
		= new BScrollView("previewScroll", fPreviewPanel, B_WILL_DRAW | B_FRAME_EVENTS, true, true);

	return BLayoutBuilder::Group<>(B_VERTICAL, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_WINDOW_INSETS)
		.Add(previewLabel)
		.Add(fPreviewPanelScroll)
		.View();
}


BView*
MainWindow::_BuildResponsePanel()
{
    fResponseStatusLabel = new BStringView("status", "");
    _SetResponseStatus("(no response yet)");

    fResponseHeadersList = new BColumnListView("responseHeaders",
        B_WILL_DRAW | B_FRAME_EVENTS | B_NAVIGABLE, B_FANCY_BORDER);
    fResponseHeadersList->AddColumn(
        new BStringColumn("Header", 180, 80, 400, 0), 0);
    fResponseHeadersList->AddColumn(
        new BStringColumn("Value", 500, 100, 2000, 0), 1);
    fResponseHeadersList->SetExplicitMaxSize(
        BSize(B_SIZE_UNSET, B_SIZE_UNLIMITED));

    fResponseBodyView = new BTextView("responseBody");
    fResponseBodyView->MakeEditable(false);

    fResponseBodyScroll = new BScrollView("responseBodyScroll",
        fResponseBodyView, B_WILL_DRAW | B_FRAME_EVENTS, false, true);
    fResponseBodyScroll->SetExplicitMaxSize(
        BSize(B_SIZE_UNSET, B_SIZE_UNLIMITED));

    // Response toolbar
	fResponseToolbar = new BToolBar(B_HORIZONTAL);

	fResponseToolbar->AddAction(M_CLEAR_RESPONSE, this, ResourceToBitmap("CLEAR_ICON"), B_TRANSLATE("Clear response"));
	fResponseToolbar->AddAction(M_COPY_RESPONSE_BODY, this, ResourceToBitmap("COPY_ICON"), B_TRANSLATE("Copy response body"));
	fResponseToolbar->AddAction(M_SAVE_RESPONSE_BODY_PANEL, this, ResourceToBitmap("SAVE_ICON"), B_TRANSLATE("Save response body"));
	fResponseToolbar->AddAction(M_OPEN_RESPONSE_MENU, this, ResourceToBitmap("OPEN_ICON"), B_TRANSLATE("Open response"));
	fResponseToolbar->AddAction(M_TOGGLE_PRETTIFY, this, ResourceToBitmap("PRETTIFY_ICON"), B_TRANSLATE("Prettify JSON"));

    BView* responseBodyTab = BLayoutBuilder::Group<>(B_VERTICAL,
        B_USE_SMALL_SPACING)
        .Add(fResponseBodyScroll)
        .View();

    fResponseTabView = new BTabView("responseTabs");
    fResponseTabView->AddTab(fResponseHeadersList);
    fResponseTabView->TabAt(0)->SetLabel(B_TRANSLATE("Headers"));

    fResponseTabView->AddTab(responseBodyTab);
    fResponseTabView->TabAt(1)->SetLabel(B_TRANSLATE("Body"));

    return BLayoutBuilder::Group<>(B_VERTICAL, B_USE_SMALL_SPACING)
    .SetInsets(B_USE_WINDOW_INSETS)
    .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
        .Add(fResponseStatusLabel, 1.0f)
		.AddGlue()
        .Add(fResponseToolbar)
        .End()
    .Add(fResponseTabView)
    .View();
}


BView*
MainWindow::_BuildHistoryPanel()
{
	fHistoryPanel = new HistoryListView("historyPanel");
	fHistoryPanel->SetInvocationMessage(new BMessage(M_SELECT_HISTORY));
	fHistoryPanel->SetSelectionMessage(new BMessage(M_HISTORY_SELECTION_CHANGED));

	BScrollView* historyScroll = new BScrollView("historyScroll", fHistoryPanel,
		B_WILL_DRAW | B_FRAME_EVENTS, false, true);

	BStringView* historyLabel = new BStringView("historyLabel", "History");
	historyLabel->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));

	fClearHistoryBtn = new IconButton("clearHistory", "CLEAR_HISTORY_ICON", new BMessage(M_CLEAR_HISTORY));
    fClearHistoryBtn->SetToolTip(B_TRANSLATE("Clear history"));

	BLayoutBuilder::Group<>(B_VERTICAL, B_USE_SMALL_SPACING)
        .SetInsets(B_USE_WINDOW_INSETS)
        .Add(historyLabel)
        .Add(historyScroll, 1.0f)
        .AddGroup(B_HORIZONTAL)
            .AddGlue()
            .Add(fClearHistoryBtn)
        .End();

    return historyLabel->Parent();
}


BView*
MainWindow::_BuildCollectionPanel()
{
	// Collection dropdown
	fCollectionMenu = new BPopUpMenu("(no collections)");
	fCollectionMenuField = new BMenuField("collectionSelect", nullptr, fCollectionMenu);

	// Collection toolbar
    fCollectionToolbar = new BToolBar(B_HORIZONTAL);
    fCollectionToolbar->AddAction(M_NEW_COLLECTION, this, ResourceToBitmap("COLLECTION_NEW_ICON"), B_TRANSLATE("New collection"));
    fCollectionToolbar->AddAction(M_DELETE_COLLECTION, this, ResourceToBitmap("COLLECTION_DELETE_ICON"), B_TRANSLATE("Delete collection"));

	BView* collectionHeader = BLayoutBuilder::Group<>(B_HORIZONTAL, B_USE_SMALL_SPACING)
								  .Add(fCollectionMenuField)
								  .Add(fCollectionToolbar)
								  .View();

	// Collection items list
	fCollectionListView = new CollectionListView("collectionItems");
	fCollectionListView->SetInvocationMessage(new BMessage(M_LOAD_COLLECTION_ITEM));
	BScrollView* collectionScroll = new BScrollView("collectionItemsScroll", fCollectionListView,
		B_WILL_DRAW | B_FRAME_EVENTS, false, true);

	return BLayoutBuilder::Group<>(B_VERTICAL, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_WINDOW_INSETS)
		.Add(collectionHeader)
		.Add(collectionScroll)
		.View();
}


BView*
MainWindow::_BuildStatusBar()
{
    fStatusLabel = new BStringView("statusLabel", "Ready");
	fStatusLabel->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));

	fStatusDetailsLabel = new BStringView("statusDetailsLabel", "");
	fStatusDetailsLabel->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));

    BView* statusBar = new BGroupView(
        "statusBar", B_VERTICAL, 0);

    BLayoutBuilder::Group<>(statusBar, B_VERTICAL, 0)
        .Add(new BSeparatorView(B_HORIZONTAL))
        .AddGroup(B_HORIZONTAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_DEFAULT_SPACING, 2,
                B_USE_DEFAULT_SPACING, 2)
            .Add(fStatusLabel, 1.0f)
            .Add(fStatusDetailsLabel, 0.0f)
        .End();

    return statusBar;
}


void
MainWindow::_SetStatus(BString text)
{
    fStatusLabel->SetText(text);
}


void
MainWindow::_SetResponseStatus(const char* text, StatusType type)
{
	rgb_color color;

	switch (type) {
		case StatusType::Success:
			color = {0, 140, 0, 255}; // Green
			break;

		case StatusType::Warning:
			color = {190, 120, 0, 255}; // Orange
			break;

		case StatusType::Error:
			color = {200, 40, 40, 255}; // Red
			break;

		case StatusType::Notice:
			color = {40, 110, 190, 255}; // Blue
			break;

		default:
			color = ui_color(B_PANEL_TEXT_COLOR);
			break;
	}

	// Set text color
	fResponseStatusLabel->SetHighColor(color);

	// Set font style
	BFont font;
	fResponseStatusLabel->GetFont(&font);

	font.SetFace(B_BOLD_FACE);

	fResponseStatusLabel->SetFont(&font);

	// Update text
	fResponseStatusLabel->SetText(text);
	fResponseStatusLabel->Invalidate();
}


// UI updates
void
MainWindow::_UpdateActions()
{
    _UpdateRequestActions();
    _UpdateResponseActions();
    _UpdateHistoryActions();
    _UpdateCollectionActions();
    _UpdateViewActions();
}


void
MainWindow::_UpdateRequestActions()
{
    const bool running = fCurrentResult.has_value();

    // Send / Cancel
	fRequestToolbar->SetActionVisible(M_SEND_REQUEST, !running);
	fRequestToolbar->SetActionVisible(M_CANCEL_REQUEST, running);

    // Main menu
    if (BMenuItem* item = fMenuBar->FindItem(M_SEND_REQUEST)) {
        item->SetLabel(running
            ? B_TRANSLATE("Cancel request")
            : B_TRANSLATE("Send request"));
    }

    // New request
    fRequestToolbar->SetActionEnabled(M_NEW_REQUEST, !running);
	fRequestToolbar->SetActionEnabled(M_SAVE_TO_COLLECTION, !running);
    _SetActionEnabled(M_NEW_REQUEST, !running);
}


void
MainWindow::_UpdateViewActions()
{
	const bool previewVisible = fRequestAreaSplit->GetLayout()->ItemAt(1)->IsVisible();
	const bool sidebarVisible = fOuterSplit->GetLayout()->ItemAt(1)->IsVisible();

	// Menu items
	fMenuBar->TogglePreview()->SetMarked(previewVisible);
	fMenuBar->ToggleSidebar()->SetMarked(sidebarVisible);
}


void
MainWindow::_UpdateCollectionActions()
{
    const bool hasCollection = fActiveCollectionIndex >= 0 && fActiveCollectionIndex < fCollections.CountItems();

    // Regular buttons
    fCollectionToolbar->SetActionEnabled(M_DELETE_COLLECTION, hasCollection);

	//fSaveButton->SetEnabled(hasCollection);

    // Toolbar and menu
    _SetActionEnabled(M_DELETE_COLLECTION, hasCollection);
    _SetActionEnabled(M_EXPORT_COLLECTION, hasCollection);
    _SetActionEnabled(M_SAVE_TO_COLLECTION, hasCollection);
}


void
MainWindow::_SetActionEnabled(uint32 command, bool enabled)
{
    if (BMenuItem* item = fMenuBar->FindItem(command))
        item->SetEnabled(enabled);
}


// Request handling
void
MainWindow::_SendRequest()
{
	if (fCurrentResult.has_value()) {
		fSession.Cancel(fCurrentResult.value());
		fCurrentResult.reset();
	}

	BUrl url(_BuildFullUrl(), false);
	if (!url.IsValid()) {
		_SetStatus("Invalid URL");
		return;
	}

	BMenuItem* marked = fMethodMenu->FindMarked();
	BString method(marked ? marked->Label() : "GET");

	BHttpRequest request(url);
	request.SetMethod(BHttpMethod(method.String()));

	BString mode = fBodyPanel->CurrentMode();
	bool bodyAllowed = (method != "GET" && method != "HEAD" && mode != "none");

	if (bodyAllowed) {
		BString body = fBodyPanel->CurrentBody();
		if (body.Length() > 0) {
			request.SetRequestBody(std::make_unique<BMemoryIO>(body.String(), body.Length()),
				fBodyPanel->CurrentContentType().String(), body.Length());
		}
	}

	// Add to history
	BMessage params = fBodyPanel->FormEditor()->CurrentValues();
	BMessage queryParams = fQueryParamsEditor->CurrentValues();

	BHttpFields requestFields;
	fAuthPanel->ApplyTo(requestFields);

	BMessage customHeaders = fHeadersPanel->CurrentHeaders();
	BMessage h;
	for (int32 i = 0; customHeaders.FindMessage("header", i, &h) == B_OK; i++) {
		BString key, value;
		h.FindString("key", &key);
		h.FindString("value", &value);
		if (key.Length() > 0)
			requestFields.AddField(key.String(), value.String());
		h.MakeEmpty();
	}

	if (requestFields.CountFields() > 0)
		request.SetFields(requestFields);

	RequestData data(method, url.UrlString(), fHeadersPanel->CurrentHeaders(), fPendingRequestBody,
		params, queryParams, fBodyPanel->CurrentMode(), fBodyPanel->CurrentFilePath(),
		fAuthPanel->CurrentType(), fAuthPanel->CurrentValues());
	HistoryItem* newItem = new HistoryItem(data);

	for (int32 i = 0; i < fHistoryPanel->CountItems(); ++i) {
		auto* existing = static_cast<HistoryItem*>(fHistoryPanel->ItemAt(i));
		if (existing->Equals(*newItem)) {
			newItem->SetCustomLabel(existing->fCustomLabel);
			BListItem* removed = fHistoryPanel->RemoveItem(i);
			delete removed;
			break;
		}
	}
	fHistoryPanel->AddItem(newItem, 0); // newest on top
	_TrimHistory();
	_UpdateHistoryActions();

	// Send request
	fHasCompletedResponse = false;
	fResponseBuffer = BPrivate::Network::make_exclusive_borrow<BMallocIO>();
	fCurrentResult = fSession.Execute(std::move(request),
		BPrivate::Network::BBorrow<BDataIO>(fResponseBuffer), BMessenger(this));

	_UpdateRequestActions();
	_UpdateResponseActions();
	fResponseHeadersList->Clear();
	fResponseBodyView->SetText("");

	// Manual timeout
	if (fAppSettings->fTimeoutSeconds > 0) {
		bigtime_t interval = static_cast<bigtime_t>(fAppSettings->fTimeoutSeconds) * 1000000;

		fRequestTimeoutRunner
			= new BMessageRunner(BMessenger(this), new BMessage(M_REQUEST_TIMEOUT), interval, 1);
	}
}

void
MainWindow::_HandleRequestCompleted(BMessage* message)
{
	using namespace BPrivate::Network::UrlEventData;

	int id = message->GetInt32(Id, -1);
	bool ok = message->GetBool(Success, false);

	if (!fCurrentResult.has_value() || id != fCurrentResult->Identity())
		return;

	_StopRequestTimeout();
	fHasCompletedResponse = true;

	if (!ok) {
		_SetStatus("Request failed");
		_SetResponseStatus("(no response)");
		fHasCompletedResponse = false;
		fCurrentResult.reset();

		_UpdateRequestActions();
		_UpdateResponseActions();
		return;
	}

	auto& status = fCurrentResult->Status();
	BString statusText;
	statusText << status.code << " " << status.text;
	StatusType type = StatusType::None;

	if (status.code >= 200 && status.code < 300)
		type = StatusType::Success;
	else if (status.code >= 300 && status.code < 400)
		type = StatusType::Notice;
	else if (status.code >= 400 && status.code < 500)
		type = StatusType::Warning;
	else if (status.code >= 500)
		type = StatusType::Error;

	_SetResponseStatus(statusText.String(), type);

	_SetStatus("Request completed");

	fResponseHeadersList->Clear();

	// Reset metadata for each new response
	fContentType = "";
	fContentLength = -1;

	if (fCurrentResult->HasFields()) {
		const BHttpFields& fields = fCurrentResult->Fields();

		for (const BHttpFields::Field& field : fields) {
			const BHttpFields::FieldName& name = field.Name();

			std::string_view value = field.Value();
			std::string_view nameView = name;

			BString headerName(nameView.data(), nameView.size());
			BString headerValue(value.data(), value.size());

			// Store important response headers
			if (headerName.ICompare("Content-Type") == 0) {
				fContentType = headerValue;
			} else if (headerName.ICompare("Content-Length") == 0) {
				char* end = nullptr;
				const char* start = headerValue.String();

				errno = 0;
				long long length = strtoll(start, &end, 10);

				if (errno == 0 && end != start && *end == '\0' && length >= 0)
					fContentLength = length;
			}

			// Populate the response headers list
			BRow* row = new BRow();

			row->SetField(new BStringField(headerName.String()), 0);
			row->SetField(new BStringField(headerValue.String()), 1);

			fResponseHeadersList->AddRow(row);
		}
	}

	// Process the response body
	BMallocIO& buffer = *fResponseBuffer;
	const void* data = buffer.Buffer();
	size_t size = buffer.BufferLength();

	if (size > 0) {
		if (_IsTextResponse()) {
			// Copy the response into fRawResponseBody
			fRawResponseBody.SetTo(static_cast<const char*>(data), size);

			_DisplayResponseBody();
		} else {
			// Binary response
			fRawResponseBody = "";

			BString message;
			message.SetToFormat("Binary response (%s, %zu bytes)\n\n"
								"Use Open" B_UTF8_ELLIPSIS "to view the response.",
				fContentType.String(), size);

			fResponseBodyView->SetText(message.String());
		}
	} else {
		fRawResponseBody = "";
		fResponseBodyView->SetText("(no body)");
	}

	fCurrentResult.reset();
	_UpdateResponseActions();
	_UpdateRequestActions();
}


void
MainWindow::_CancelCurrentRequest()
{
	if (!fCurrentResult.has_value())
		return;

	fSession.Cancel(fCurrentResult.value());
	fCurrentResult.reset();

	_StopRequestTimeout();
}


void
MainWindow::_StopRequestTimeout()
{
	delete fRequestTimeoutRunner;
	fRequestTimeoutRunner = nullptr;
}


void
MainWindow::_LoadRequestData(const RequestData& data)
{
	fUrlField->SetText(data.fUrl.String());
	fBodyPanel->LoadFrom(data.fBodyMode, data.fBody, data.fParams, data.fFilePath);

	for (int32 i = 0; i < fMethodMenu->CountItems(); ++i) {
		BMenuItem* mi = fMethodMenu->ItemAt(i);
		if (data.fMethod == mi->Label()) {
			mi->SetMarked(true);
			break;
		}
	}

	BString username, password, token, headerName, headerValue;
	data.fAuthValues.FindString("username", &username);
	data.fAuthValues.FindString("password", &password);
	data.fAuthValues.FindString("token", &token);
	data.fAuthValues.FindString("headerName", &headerName);
	data.fAuthValues.FindString("headerValue", &headerValue);

	fAuthPanel->LoadFrom(data.fAuthType, data.fAuthValues);
	fQueryParamsEditor->LoadFrom(data.fQueryParams);
	fHeadersPanel->LoadFrom(data.fCustomHeaders);
}


BString
MainWindow::_BuildFullUrl() const
{
	BString url(fUrlField->Text());
	BString params = fQueryParamsEditor->FormEncodedValues();

	if (params.IsEmpty())
		return url;

	url << (url.FindFirst('?') >= 0 ? "&" : "?");
	url << params;

	return url;
}


BMessage
MainWindow::_ComputedHeaders() const
{
	BMessage headers;

	BString urlText = _BuildFullUrl();
	BUrl url(urlText, false);
	if (url.IsValid()) {
		BMessage h;
		h.AddString("key", "Host");
		h.AddString("value", url.Host());
		headers.AddMessage("header", &h);
	}

	BMenuItem* marked = fMethodMenu->FindMarked();
	BString method(marked ? marked->Label() : "GET");
	bool bodyAllowed = (method != "GET" && method != "HEAD" && fBodyPanel->CurrentMode() != "none");

	if (bodyAllowed) {
		BString body = fBodyPanel->CurrentBody();
		if (body.Length() > 0) {
			BMessage h;
			h.AddString("key", "Content-Type");
			h.AddString("value", fBodyPanel->CurrentContentType());
			headers.AddMessage("header", &h);

			BMessage h2;
			h2.AddString("key", "Content-Length");
			BString len;
			len << body.Length();
			h2.AddString("value", len);
			headers.AddMessage("header", &h2);
		}
	}

	BHttpFields authFields;
	fAuthPanel->ApplyTo(authFields);
	for (const BHttpFields::Field& field : authFields) {
		std::string_view name = field.Name();
		std::string_view value = field.Value();
		BMessage h;
		h.AddString("key", BString(name.data(), name.size()));
		h.AddString("value", BString(value.data(), value.size()));
		headers.AddMessage("header", &h);
	}

	return headers;
}


void
MainWindow::_ApplyDefaultUserAgent()
{
	if (fAppSettings->fDefaultUserAgent.Length() > 0) {
		fHeadersPanel->AddCustomHeaderIfMissing("User-Agent", fAppSettings->fDefaultUserAgent);
		_UpdatePreview();
	}
}


// Response handling
void
MainWindow::_ClearResponse()
{
    if (fCurrentResult.has_value())
        fSession.Cancel(fCurrentResult.value());

    // Reset response state.
    fHasCompletedResponse = false;
    fRawResponseBody = "";
    fContentType = "";
    fContentLength = -1;

    if (fResponseBuffer.HasValue() && !fCurrentResult.has_value())
        fResponseBuffer->SetSize(0);

	_SetResponseStatus("(no response yet)");
	_SetStatus("Response cleared");
    fResponseHeadersList->Clear();
    fResponseBodyView->SetText("");

    _UpdateResponseActions();
}


void
MainWindow::_DisplayResponseBody()
{
	BString displayText = fRawResponseBody;

	if (fPrettifyEnabled) {
		try {
			nlohmann::json parsed = nlohmann::json::parse(fRawResponseBody.String());
			displayText = parsed.dump(2).c_str();
		} catch (const nlohmann::json::parse_error&) {
		}
	}

	int32 length = displayText.Length();
	if (fAppSettings->fMaxResponseSize > 0 && length > fAppSettings->fMaxResponseSize) {
		BString truncated;
		truncated.SetTo(displayText.String(), (int32)fAppSettings->fMaxResponseSize);
		BString notice;
		notice << "\n\n[Response truncated, showing "
			   << (fAppSettings->fMaxResponseSize / (1024 * 1024)) << " MB of "
			   << (length / (1024 * 1024)) << " MB. Adjust the limit in Settings.]";
		BString response;
		response << truncated << notice;
		fResponseBodyView->SetText((notice).String());
	} else {
		fResponseBodyView->SetText(displayText.String());
	}
}


void
MainWindow::_UpdateResponseActions()
{
	bool hasBody = fHasCompletedResponse && fResponseBuffer.HasValue()
		&& fResponseBuffer->BufferLength() > 0;

	bool isText = hasBody && _IsTextResponse();
	bool isJson = hasBody && _IsJsonResponse();

	// Response actions
	fResponseToolbar->SetActionEnabled(M_COPY_RESPONSE_BODY, isText);
	fResponseToolbar->SetActionEnabled(M_SAVE_RESPONSE_BODY_PANEL, hasBody);
	fResponseToolbar->SetActionEnabled(M_OPEN_RESPONSE_MENU, hasBody);

	// Formatting options
	fResponseToolbar->SetActionEnabled(M_TOGGLE_PRETTIFY, isJson);
	fResponseToolbar->SetActionPressed(M_TOGGLE_PRETTIFY, fPrettifyEnabled);

	// Toolbar and menu
    _SetActionEnabled(M_CLEAR_RESPONSE, fHasCompletedResponse);
    _SetActionEnabled(M_COPY_RESPONSE_BODY, isText);
    _SetActionEnabled(M_SAVE_RESPONSE_BODY_PANEL, hasBody);
    _SetActionEnabled(M_OPEN_RESPONSE_MENU, hasBody);
    _SetActionEnabled(M_TOGGLE_PRETTIFY, isJson);
}


bool
MainWindow::_IsTextResponse() const
{
	BString mimeType(fContentType);

	// Remove charset and other parameters
	int32 separator = mimeType.FindFirst(';');
	if (separator >= 0)
		mimeType.Truncate(separator);

	mimeType.Trim();
	mimeType.ToLower();

	if (mimeType.StartsWith("text/"))
		return true;

	if (mimeType == "application/json" || mimeType.EndsWith("+json"))
		return true;

	if (mimeType == "application/xml" || mimeType.EndsWith("+xml"))
		return true;

	if (mimeType == "application/javascript")
		return true;

	return false;
}


bool
MainWindow::_IsJsonResponse() const
{
	BString mimeType(fContentType);

	int32 separator = mimeType.FindFirst(';');
	if (separator >= 0)
		mimeType.Truncate(separator);

	mimeType.Trim();
	mimeType.ToLower();

	return mimeType == "application/json" || mimeType == "text/json" || mimeType.EndsWith("+json");
}


BString
MainWindow::_FormatFileSize(int64 bytes)
{
	BString result;
	if (bytes < 1024)
		result << bytes << " B";
	else if (bytes < 1024 * 1024)
		result << (bytes / 1024.0f) << " KB";
	else
		result << (bytes / (1024.0f * 1024.0f)) << " MB";
	return result;
}


// Preview
void
MainWindow::_UpdatePreview()
{
	BMenuItem* marked = fMethodMenu->FindMarked();
	BString method(marked ? marked->Label() : "GET");
	BString urlText = _BuildFullUrl();

	BUrl url(urlText, false);

	BString preview;
	preview << method << " " << urlText << " HTTP/1.1\n";
	if (url.IsValid())
		preview << "Host: " << url.Host() << "\n";

	fHeadersPanel->SetComputedHeaders(_ComputedHeaders());
	BHttpFields previewFields;
	fAuthPanel->ApplyTo(previewFields);
	for (const BHttpFields::Field& field : previewFields) {
		std::string_view name = field.Name();
		std::string_view value = field.Value();
		preview << BString(name.data(), name.size()) << ": " << BString(value.data(), value.size())
				<< "\n";
	}

	// Custom headers
	BMessage customHeaders = fHeadersPanel->CurrentHeaders();
	BMessage h;
	for (int32 i = 0; customHeaders.FindMessage("header", i, &h) == B_OK; i++) {
		BString key, value;
		h.FindString("key", &key);
		h.FindString("value", &value);
		preview << key << ": " << value << "\n";
		h.MakeEmpty();
	}

	BString mode = fBodyPanel->CurrentMode();
	bool bodyAllowed = (method != "GET" && method != "HEAD" && mode != "none");

	if (bodyAllowed) {
		if (mode == "file") {
			BString path = fBodyPanel->CurrentFilePath();
			if (path.Length() > 0) {
				preview << "Content-Type: " << fBodyPanel->CurrentContentType() << "\n";
				preview << "Content-Length: " << fBodyPanel->CurrentBodyLength() << "\n\n";
				preview << "[File: " << path << ", "
						<< _FormatFileSize(fBodyPanel->CurrentBodyLength()) << "]";
			}
		} else {
			BString body = fBodyPanel->CurrentBody();
			if (body.Length() > 0) {
				preview << "Content-Type: " << fBodyPanel->CurrentContentType() << "\n";
				preview << "Content-Length: " << body.Length() << "\n\n";
				preview << body;
			}
		}
	}

	fPreviewPanel->SetText(preview.String());
}


// History
void
MainWindow::_HandleHistorySelection()
{
	int32 index = fHistoryPanel->CurrentSelection();
	if (index >= 0) {
		HistoryItem* item = static_cast<HistoryItem*>(fHistoryPanel->ItemAt(index));

		if (item != nullptr)
			_LoadRequestData(item->fData);
	}
}


void
MainWindow::_DeleteSelectedHistoryItems()
{
	BList selectedItems;
	int32 index;
	for (int32 i = 0; (index = fHistoryPanel->CurrentSelection(i)) >= 0; ++i)
		selectedItems.AddItem((void*)(addr_t)index);

	if (selectedItems.CountItems() == 0)
		return;

	for (int32 i = selectedItems.CountItems() - 1; i >= 0; i--) {
		int32 idx = (int32)(addr_t)selectedItems.ItemAt(i);
		BListItem* item = fHistoryPanel->RemoveItem(idx);
		delete item;
	}

	_UpdateHistoryActions();
	_SaveSettings(); // Avoid stale history on disk
}


void
MainWindow::_UpdateHistoryActions()
{
	const bool hasHistory = fHistoryPanel->CountItems() > 0;
    fClearHistoryBtn->SetEnabled(hasHistory);
    _SetActionEnabled(M_CLEAR_HISTORY, hasHistory);
}


void
MainWindow::_CopyHistoryUrl()
{
	int32 index = fHistoryPanel->CurrentSelection();
	if (index < 0)
		return;

	auto* item = static_cast<HistoryItem*>(fHistoryPanel->ItemAt(index));

	if (item != nullptr)
		_CopyTextToClipboard(item->fData.fUrl);
}


void
MainWindow::_ShowRenameHistoryDialog()
{
	int32 index = fHistoryPanel->CurrentSelection();
	if (index < 0)
		return;

	auto* item = static_cast<HistoryItem*>(fHistoryPanel->ItemAt(index));

	BRect frame(0, 0, 280, 60);
	frame.OffsetTo(Frame().left + 60, Frame().top + 60);

	RenameWindow* win = new RenameWindow(frame, item->Text(), index, BMessenger(this),
		M_RENAME_HISTORY_ITEM);
	win->Show();
}


void
MainWindow::_RenameHistoryItem(BMessage* message)
{
    int32 index;
    BString label;

    if (message->FindInt32("index", &index) != B_OK
        || message->FindString("label", &label) != B_OK) {
        return;
    }

    if (index >= 0 && index < fHistoryPanel->CountItems()) {
        auto* item = static_cast<HistoryItem*>(fHistoryPanel->ItemAt(index));

        item->SetCustomLabel(label);
        fHistoryPanel->InvalidateItem(index);
        _SaveSettings();
    }
}


void
MainWindow::_ClearHistory()
{
	BAlert* alert = new BAlert("Clear history",
		"Remove all items from the request history? This cannot be undone.", "Cancel",
		"Clear", nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT);

	alert->SetShortcut(0, B_ESCAPE);
	if (alert->Go() == 1) {
		fHistoryPanel->MakeEmpty();
		_SaveSettings(); // Avoid stale history on disk
	}
	_UpdateHistoryActions();
}


void
MainWindow::_TrimHistory()
{
	while (fHistoryPanel->CountItems() > fAppSettings->fMaxHistoryItems) {
		BListItem* item = fHistoryPanel->RemoveItem(fHistoryPanel->CountItems() - 1);
		delete item;
	}
	_UpdateHistoryActions();
}


// Collections
void
MainWindow::_SelectCollection(BMessage* message)
{
	int32 index;
	if (message->FindInt32("index", &index) != B_OK)
		return;

	fActiveCollectionIndex = index;
	_RefreshCollectionMenu();
	_RefreshCollectionItemList();
}

void
MainWindow::_ShowNewCollectionDialog()
{
	BRect frame(0, 0, 280, 60);
	frame.OffsetTo(Frame().left + 60, Frame().top + 60);
	RenameWindow* win
		= new RenameWindow(frame, "", -1, BMessenger(this), M_CREATE_COLLECTION);
	win->SetTitle("New collection");
	win->Show();
}


void
MainWindow::_CreateCollection(BMessage* message)
{
    BString label;

    if (message->FindString("label", &label) != B_OK
        || label.Length() == 0) {
        return;
    }

    Collection* collection = new Collection(label);

    fCollections.AddItem(collection);
    fActiveCollectionIndex = fCollections.CountItems() - 1;

    _SaveCollection(collection);
    _SaveCollectionsIndex();
    _RefreshCollectionMenu();
    _RefreshCollectionItemList();
}


void
MainWindow::_DeleteCollection()
{
    if (fActiveCollectionIndex < 0)
        return;

    BString collectionName
        = fCollections.ItemAt(fActiveCollectionIndex)->Name().String();

    BString alertMsg;
    alertMsg.SetToFormat(
        "Delete the collection '%s' permanently?\n"
        "This cannot be undone.",
        collectionName.String());

    BAlert* alert = new BAlert("Delete collection", alertMsg,
        "Cancel", "Delete", nullptr,
        B_WIDTH_AS_USUAL, B_WARNING_ALERT);

    alert->SetShortcut(0, B_ESCAPE);
    alert->Go(new BInvoker(new BMessage(M_CONFIRM_DELETE_COLLECTION), this));
}


void
MainWindow::_ConfirmDeleteCollection(BMessage* message)
{
    int32 which = message->GetInt32("which", -1);

    if (which != 1 || fActiveCollectionIndex < 0)
        return;

    Collection* collection
        = fCollections.ItemAt(fActiveCollectionIndex);

    if (collection == nullptr)
        return;

    BPath dirPath;
    _CollectionsDirectory(dirPath);

    BPath filePath(dirPath);
    filePath.Append(collection->FileName());

    BEntry(filePath.Path()).Remove();

    fCollections.RemoveItemAt(fActiveCollectionIndex);
    delete collection;

    fActiveCollectionIndex
        = fCollections.CountItems() > 0 ? 0 : -1;

    _SaveCollectionsIndex();
    _RefreshCollectionMenu();
    _RefreshCollectionItemList();
}


void
MainWindow::_SaveToCollection()
{
    if (fActiveCollectionIndex < 0) {
        BAlert* alert = new BAlert("save",
            "No active collection - create one first", "OK");

        alert->SetShortcut(0, B_ESCAPE);
        alert->Go();
        return;
    }

    Collection* collection
        = fCollections.ItemAt(fActiveCollectionIndex);

    if (collection == nullptr)
        return;

    BMenuItem* marked = fMethodMenu->FindMarked();
    BString method(marked ? marked->Label() : "GET");
    BString urlText(fUrlField->Text());
    BString bodyText(fBodyPanel->CurrentBody());

    BMessage params = fBodyPanel->FormEditor()->CurrentValues();
    BMessage queryParams = fQueryParamsEditor->CurrentValues();
    BMessage customHeaders = fHeadersPanel->CurrentHeaders();

    RequestData data(method, urlText, customHeaders, bodyText,
        params, queryParams, fBodyPanel->CurrentMode(),
        fBodyPanel->CurrentFilePath(), fAuthPanel->CurrentType(),
        fAuthPanel->CurrentValues());

    collection->AddItem(new CollectionItem(data));

    _SaveCollection(collection);
    _RefreshCollectionItemList();

    fStatusLabel->SetText("Saved to collection");
}


void
MainWindow::_LoadCollectionItem()
{
	int32 index = fCollectionListView->CurrentSelection();
	if (index < 0 || fActiveCollectionIndex < 0)
		return;

	Collection* collection = fCollections.ItemAt(fActiveCollectionIndex);
	if (collection == nullptr)
		return;
	CollectionItem* item = collection->ItemAt(index);
	if (item != nullptr)
		_LoadRequestData(item->fData);
}


void
MainWindow::_ShowRenameCollectionItemDialog()
{
	int32 index = fCollectionListView->CurrentSelection();
	if (index < 0 || fActiveCollectionIndex < 0)
		return;

	CollectionItem* item = fCollections.ItemAt(fActiveCollectionIndex)->ItemAt(index);
	if (item == nullptr)
		return;

	BRect frame(0, 0, 280, 60);
	frame.OffsetTo(Frame().left + 60, Frame().top + 60);
	RenameWindow* win = new RenameWindow(frame, item->Text(), index, BMessenger(this),
		M_RENAME_COLLECTION_ITEM);
	win->Show();
}


void
MainWindow::_RenameCollectionItem(BMessage* message)
{
    int32 index;
    BString label;

    if (message->FindInt32("index", &index) != B_OK
        || message->FindString("label", &label) != B_OK) {
        return;
    }

    if (fActiveCollectionIndex < 0)
        return;

    Collection* collection
        = fCollections.ItemAt(fActiveCollectionIndex);

    if (collection == nullptr)
        return;

    CollectionItem* item = collection->ItemAt(index);

    if (item != nullptr) {
        item->SetCustomLabel(label);
        _SaveCollection(collection);
        _RefreshCollectionItemList();
    }
}


void
MainWindow::_DeleteCollectionItem()
{
	int32 index = fCollectionListView->CurrentSelection();
	if (index < 0 || fActiveCollectionIndex < 0)
		return;

	Collection* collection = fCollections.ItemAt(fActiveCollectionIndex);
	if (collection == nullptr)
		return;
	CollectionItem* removed = collection->RemoveItem(index);
	delete removed;
	_SaveCollection(collection);
	_RefreshCollectionItemList();
	return;
}


void
MainWindow::_ShowExportCollectionPanel()
{
	if (fActiveCollectionIndex < 0) {
		BAlert* alert = new BAlert("export", "No active collections - create one first", "OK");
		alert->SetShortcut(0, B_ESCAPE);
		alert->Go();
		return;
	}

	Collection* collection = fCollections.ItemAt(fActiveCollectionIndex);
	if (collection == nullptr)
		return;

	if (fExportFilePanel == nullptr) {
		BMessenger messenger(this);
		fExportFilePanel = new BFilePanel(B_SAVE_PANEL, &messenger, nullptr, 0, false);
	}
	fExportFilePanel->SetMessage(new BMessage(M_EXPORT_COLLECTION_SAVE));

	fPendingExportCollection = collection;

	BString suggestedName = collection->Name();
	suggestedName << ".json";
	fExportFilePanel->SetSaveText(suggestedName.String());
	fExportFilePanel->Show();
}


void
MainWindow::_ExportCollection(BMessage* message)
{
	entry_ref dirRef;
	BString name;
	if (message->FindRef("directory", &dirRef) != B_OK
		|| message->FindString("name", &name) != B_OK) {
		fPendingExportCollection = nullptr;
		return;
	}

	if (fPendingExportCollection == nullptr)
		return;

	BPath dirPath(&dirRef);
	BPath filePath(dirPath);
	filePath.Append(name.String());

	status_t status
		= CollectionExporter::Export(fPendingExportCollection, BString(filePath.Path()));
	_SetStatus(status == B_OK ? "Collection exported" : "Export failed");

	fPendingExportCollection = nullptr;
}


void
MainWindow::_ShowImportCollectionPanel()
{
    if (fImportFilePanel == nullptr) {
        BMessenger messenger(this);
        fImportFilePanel = new BFilePanel(
            B_OPEN_PANEL, &messenger, nullptr, 0, false);
    }

    fImportFilePanel->SetMessage(
        new BMessage(M_IMPORT_COLLECTION_SELECTED));

    fImportFilePanel->Show();
}


void
MainWindow::_ImportCollection(BMessage* message)
{
    entry_ref ref;

    if (message->FindRef("refs", &ref) != B_OK)
        return;

    BPath path(&ref);

    Collection* imported = nullptr;
    BString error;

    status_t status = CollectionImporter::Import(
        BString(path.Path()), imported, error);

    if (status != B_OK) {
        BAlert* alert = new BAlert(
            "Import failed", error.String(), "OK");

        alert->Go();
        return;
    }

    fCollections.AddItem(imported);
    fActiveCollectionIndex = fCollections.CountItems() - 1;

    _SaveCollection(imported);
    _SaveCollectionsIndex();
    _RefreshCollectionMenu();
    _RefreshCollectionItemList();

    _SetStatus("Collection imported");
}


void
MainWindow::_CopyCollectionUrl()
{
	int32 index = fCollectionListView->CurrentSelection();
	if (index < 0 || fActiveCollectionIndex < 0)
		return;

	Collection* collection = fCollections.ItemAt(fActiveCollectionIndex);
	if (collection == nullptr)
		return;

	CollectionItem* item = collection->ItemAt(index);
	if (item != nullptr)
		_CopyTextToClipboard(item->fData.fUrl);
}

status_t
MainWindow::_CollectionsDirectory(BPath& path)
{
	status_t status = find_directory(B_USER_SETTINGS_DIRECTORY, &path);
	if (status != B_OK)
		return status;

	status = path.Append(kSettingsDirName);
	if (status != B_OK)
		return status;

	status = path.Append(kCollectionsDirName);
	if (status != B_OK)
		return status;

	return create_directory(path.Path(), 0755);
}


status_t
MainWindow::_SaveCollection(Collection* collection)
{
	BPath dirPath;
	status_t status = _CollectionsDirectory(dirPath);
	if (status != B_OK)
		return status;

	BPath filePath(dirPath);
	status = filePath.Append(collection->FileName());
	if (status != B_OK)
		return status;

	BFile file;
	status = file.SetTo(filePath.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (status != B_OK)
		return status;

	BMessage archive;
	collection->Archive(archive);
	return archive.Flatten(&file);
}


status_t
MainWindow::_LoadCollection(const BString& fileName, Collection*& outCollection)
{
	BPath dirPath;
	status_t status = _CollectionsDirectory(dirPath);
	if (status != B_OK)
		return status;

	BPath filePath(dirPath);
	status = filePath.Append(fileName);
	if (status != B_OK)
		return status;

	BFile file;
	status = file.SetTo(filePath.Path(), B_READ_ONLY);
	if (status != B_OK)
		return status;

	BMessage archive;
	status = archive.Unflatten(&file);
	if (status != B_OK)
		return status;

	outCollection = new Collection(archive);
	outCollection->SetFileName(fileName);
	return B_OK;
}


status_t
MainWindow::_SaveCollectionsIndex()
{
	BPath dirPath;
	status_t status = _CollectionsDirectory(dirPath);
	if (status != B_OK)
		return status;

	BPath indexPath(dirPath);
	status = indexPath.Append(kCollectionsIndexFileName);
	if (status != B_OK)
		return status;

	BFile file;
	status = file.SetTo(indexPath.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (status != B_OK)
		return status;

	BMessage index;
	for (int32 i = 0; i < fCollections.CountItems(); ++i)
		index.AddString("fileName", fCollections.ItemAt(i)->FileName());

	if (fActiveCollectionIndex >= 0 && fActiveCollectionIndex < fCollections.CountItems())
		index.AddString("activeFileName", fCollections.ItemAt(fActiveCollectionIndex)->FileName());

	return index.Flatten(&file);
}


status_t
MainWindow::_LoadCollectionsIndex()
{
	BPath dirPath;
	status_t status = _CollectionsDirectory(dirPath);
	if (status != B_OK)
		return status;

	BPath indexPath(dirPath);
	status = indexPath.Append(kCollectionsIndexFileName);
	if (status != B_OK)
		return status;

	BFile file;
	status = file.SetTo(indexPath.Path(), B_READ_ONLY);
	if (status != B_OK)
		return B_OK; // no index yet (first run)

	BMessage index;
	status = index.Unflatten(&file);
	if (status != B_OK)
		return status;

	BString fileName;
	for (int32 i = 0; index.FindString("fileName", i, &fileName) == B_OK; ++i) {
		Collection* collection = nullptr;
		if (_LoadCollection(fileName, collection) == B_OK)
			fCollections.AddItem(collection);
	}

	fActiveCollectionIndex = -1; // default: none, if nothing matches

	BString activeFileName;
	if (index.FindString("activeFileName", &activeFileName) == B_OK) {
		for (int32 i = 0; i < fCollections.CountItems(); ++i) {
			if (fCollections.ItemAt(i)->FileName() == activeFileName) {
				fActiveCollectionIndex = i;
				break;
			}
		}
	}

	_RefreshCollectionMenu();

	return B_OK;
}


void
MainWindow::_RefreshCollectionMenu()
{
	for (int32 i = fCollectionMenu->CountItems() - 1; i >= 0; --i)
		delete fCollectionMenu->RemoveItem(i);

	for (int32 i = 0; i < fCollections.CountItems(); ++i) {
		BMessage* msg = new BMessage(M_SELECT_COLLECTION);
		msg->AddInt32("index", i);
		BMenuItem* item = new BMenuItem(fCollections.ItemAt(i)->Name().String(), msg);
		fCollectionMenu->AddItem(item);
		if (i == fActiveCollectionIndex)
			item->SetMarked(true);
	}
	fCollectionMenu->SetTargetForItems(this);

	if (fActiveCollectionIndex >= 0 && fActiveCollectionIndex < fCollections.CountItems()) {
		fCollectionMenuField->MenuItem()->SetLabel(
			fCollections.ItemAt(fActiveCollectionIndex)->Name().String());
	} else {
		fCollectionMenuField->MenuItem()->SetLabel("(no collections)");
	}

	_UpdateCollectionActions();

}


void
MainWindow::_RefreshCollectionItemList()
{
	fCollectionListView->MakeEmpty();

	if (fActiveCollectionIndex < 0 || fActiveCollectionIndex >= fCollections.CountItems())
		return;

	Collection* collection = fCollections.ItemAt(fActiveCollectionIndex);
	for (int32 i = 0; i < collection->CountItems(); ++i)
		fCollectionListView->AddItem(new BStringItem(collection->ItemAt(i)->Text()));
}


// Clipboard
status_t
MainWindow::_CopyTextToClipboard(const BString& text)
{
    if (!be_clipboard->Lock())
        return B_ERROR;

    be_clipboard->Clear();

    BMessage* clip = be_clipboard->Data();
    status_t status = B_ERROR;

    if (clip != nullptr) {
        status = clip->AddData("text/plain", B_MIME_TYPE,
            text.String(), text.Length());

        if (status == B_OK)
            status = be_clipboard->Commit();
    }

    be_clipboard->Unlock();

    return status;
}


// Settings
status_t
MainWindow::_LoadSettings(BMessage& settings)
{
	BPath path;
	status_t status;
	status = find_directory(B_USER_SETTINGS_DIRECTORY, &path);
	if (status != B_OK)
		return status;

	status = path.Append(kSettingsDirName);
	if (status != B_OK)
		return status;

	status = path.Append(kSettingsFile);
	if (status != B_OK)
		return status;

	BFile file;
	status = file.SetTo(path.Path(), B_READ_ONLY);
	if (status != B_OK)
		return status;

	return settings.Unflatten(&file);
}


status_t
MainWindow::_SaveSettings()
{
	BPath path;
	status_t status = find_directory(B_USER_SETTINGS_DIRECTORY, &path);
	if (status != B_OK)
		return status;

	status = path.Append(kSettingsDirName);
	if (status != B_OK)
		return status;

	status = create_directory(path.Path(), 0755);
	if (status != B_OK)
		return status;

	status = path.Append(kSettingsFile);
	if (status != B_OK)
		return status;

	BFile file;
	status = file.SetTo(path.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (status != B_OK)
		return status;

	BMessage settings;
	settings.AddRect("main_window_rect", Frame());

	settings.AddBool("showPreview", !fRequestAreaSplit->IsItemCollapsed(1));
	settings.AddBool("showSidebar", !fOuterSplit->IsItemCollapsed(1));
	settings.AddBool("prettifyEnabled", fPrettifyEnabled);

	if (fAppSettings->fSaveFieldsOnExit) {
		// save current values
		BMenuItem* marked = fMethodMenu->FindMarked();
		BString method = marked ? marked->Label() : "GET";

		RequestData current(method, fUrlField->Text(), fHeadersPanel->CurrentHeaders(),
			fBodyPanel->CurrentBody(), fBodyPanel->FormEditor()->CurrentValues(),
			fQueryParamsEditor->CurrentValues(), fBodyPanel->CurrentMode(),
			fBodyPanel->CurrentFilePath(), fAuthPanel->CurrentType(), fAuthPanel->CurrentValues());

		BMessage currentArchive;
		current.Archive(currentArchive);
		settings.AddMessage("currentRequest", &currentArchive);

		// save history
		for (int32 i = 0; i < fHistoryPanel->CountItems(); ++i) {
			auto* item = static_cast<HistoryItem*>(fHistoryPanel->ItemAt(i));
			BMessage itemArchive;
			item->Archive(itemArchive);
			settings.AddMessage("historyItem", &itemArchive);
		}
	}

	if (status == B_OK)
		status = settings.Flatten(&file);

	return status;
}


void
MainWindow::_RestoreValues(BMessage& settings)
{
	// Restore window size/position
	BRect frame;
	if (settings.FindRect("main_window_rect", &frame) == B_OK) {
		MoveTo(frame.LeftTop());
		ResizeTo(frame.Width(), frame.Height());
		MoveOnScreen();
	}

	bool showPreview;
	if (settings.FindBool("showPreview", &showPreview) == B_OK)
		fRequestAreaSplit->SetItemCollapsed(1, !showPreview);

	bool showSidebar;
	if (settings.FindBool("showSidebar", &showSidebar) == B_OK)
		fOuterSplit->SetItemCollapsed(1, !showSidebar);

	bool prettifyEnabled;
	if (settings.FindBool("prettifyEnabled", &prettifyEnabled) == B_OK)
		fPrettifyEnabled = prettifyEnabled;

	_UpdateViewActions();

	if (fAppSettings->fSaveFieldsOnExit) {
		// Restore fields
		BMessage currentArchive;
		if (settings.FindMessage("currentRequest", &currentArchive) == B_OK) {
			RequestData current(currentArchive);
			_LoadRequestData(current);
		}

		// Restore history
		fHistoryPanel->MakeEmpty(); // just in case

		BMessage itemArchive;
		for (int32 i = 0; settings.FindMessage("historyItem", i, &itemArchive) == B_OK; ++i) {
			fHistoryPanel->AddItem(new HistoryItem(itemArchive));
			itemArchive.MakeEmpty();
		}
	}
	_UpdateHistoryActions();
}


void
MainWindow::_ApplySettings()
{
	fResponseBodyView->SetWordWrap(fAppSettings->fWordWrap);
	fPreviewPanel->SetWordWrap(fAppSettings->fWordWrap);
	_TrimHistory();
}
