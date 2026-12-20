// what the sdl host gives the graphics backend: the window, made and changed on the main thread as sdl wants.
#pragma once

struct SDL_Window;

namespace port::sdl {

// makes the window for an opengl context, at the size the game draws at. AIWHA_NOPRESENT keeps it hidden. null when
// there is no display.
SDL_Window* OpenWindow(int width, int height);
// the size the game draws at: the window fits itself to it, and the pointer is read against it
void SetImageSize(int width, int height);
void SetFullscreen(bool fullscreen);
bool IsFullscreen();
// where the game image sits in the window's pixels: the largest rectangle of its shape that fits, centred
void ImageRect(int windowWidth, int windowHeight, int& x, int& y, int& width, int& height);

}
