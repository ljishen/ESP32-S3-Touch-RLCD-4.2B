// Store: the apps of the signed catalog (svc/store.h), to install, update,
// open and remove. A list of apps, and a page for each.
#pragma once

#include <memory>
#include <string>

#include "svc/store.h"
#include "ui/nav_stack.h"
#include "ui/screen.h"

namespace app::store {

// Routes: svc::store::kAppPageRoute + an id is that app's page, and that +
// svc::store::kPreviewRoute its preview, which opens once the page has the
// details (on the page alone when they have no screenshots). None is listed
// in AppInfo::routes, as the ids are the catalog's: the assistant shows a page
// with self.store.show.
std::unique_ptr<ui::Screen> makeRoot();
void openRoute(ui::NavStack& nav, const char* route);
std::string route(const ui::NavStack& nav);

}  // namespace app::store
