// Photos: a grid of thumbnails and a full-screen viewer over svc/photos.
#pragma once

#include <memory>

#include "ui/screen.h"

namespace app::photos {

std::unique_ptr<ui::Screen> makeRoot();

}  // namespace app::photos
