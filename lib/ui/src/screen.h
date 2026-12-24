#pragma once
#include <Adafruit_GFX.h>

#include "view.h"

// Zeichnet eine View auf 128x64 Pixel. Die obersten 16 Zeilen sind bei den üblichen Modulen gelb.
void drawView(Adafruit_GFX& gfx, const View& view);
