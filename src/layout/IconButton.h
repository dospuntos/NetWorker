/*
 * Copyright 2026, Johan Wagenheim
 * All rights reserved. Distributed under the terms of the MIT license.
 */

#ifndef ICONBUTTON_H
#define ICONBUTTON_H

#include <Button.h>
#include <Bitmap.h>

class IconButton : public BButton {
public:
                        IconButton(const char* name,
                            const char* iconResource,
                            BMessage* message);
                        ~IconButton();
    void                SetIcon(const char* iconResource);
	void				MouseMoved(BPoint point, uint32 transit, const BMessage* message) override;

protected:
    void                Draw(BRect updateRect) override;

private:
    BBitmap*            fIcon;
    BBitmap*            _LoadIcon(const char* resourceName);
	bool				fMouseOver;
};

#endif // ICONBUTTON_H
