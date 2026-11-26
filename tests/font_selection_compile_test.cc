#include <M5Unified.h>

// This deliberately models the concrete M5GFX font pointer types from the
// user's ESP32 3.3.6-cn diagnostics: BMPfont* and GLCDfont* are siblings.
// They can each convert to IFont*, but cannot be selected by a raw ?: operator.
static void selectRadioFont(bool big) {
    if (big) {
        M5.Display.setFont(&fonts::Font2);
    } else {
        M5.Display.setFont(&fonts::Font0);
    }
}

int main() {
    selectRadioFont(false);
    selectRadioFont(true);
    return 0;
}
