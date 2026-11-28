#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef FAKE_SDL
int SDL_GL_SetSwapInterval(int interval) { return interval; }
int SDL_NumJoysticks(void) { return 0; }
int SDL_IsGameController(int idx) { (void)idx; return 0; }
void *SDL_GameControllerOpen(int idx) { (void)idx; return NULL; }
void SDL_GameControllerClose(void *gc) { (void)gc; }
int SDL_GameControllerGetAttached(void *gc) { (void)gc; return 0; }
void *SDL_GameControllerGetJoystick(void *gc) { (void)gc; return NULL; }
int SDL_JoystickInstanceID(void *joy) { (void)joy; return -1; }
int SDL_JoystickGetAttached(void *joy) { (void)joy; return 0; }
uint8_t SDL_GameControllerGetButton(void *gc, int btn) { (void)gc; (void)btn; return 0; }
int16_t SDL_GameControllerGetAxis(void *gc, int axis) { (void)gc; (void)axis; return 0; }
int SDL_PollEvent(void *ev) { (void)ev; return 0; }
void SDL_GL_SwapWindow(void *win) { (void)win; }
#else
int SDL_GL_SetSwapInterval(int interval);
int SDL_NumJoysticks(void);
int SDL_IsGameController(int idx);
void *SDL_GameControllerOpen(int idx);
int SDL_GameControllerGetAttached(void *gc);
void *SDL_GameControllerGetJoystick(void *gc);
int SDL_JoystickInstanceID(void *joy);
uint8_t SDL_GameControllerGetButton(void *gc, int btn);
int SDL_PollEvent(void *ev);
void SDL_GL_SwapWindow(void *win);

int main(void)
{
	SDL_GL_SetSwapInterval(0);
	if (getenv("CQ_PROBE_VPAD")) {
		if (SDL_NumJoysticks() != 1 || !SDL_IsGameController(0))
			return 11;
		void *gc = SDL_GameControllerOpen(0);
		if (!gc || !SDL_GameControllerGetAttached(gc))
			return 12;
		void *joy = SDL_GameControllerGetJoystick(gc);
		if (!joy || SDL_JoystickInstanceID(joy) < 100)
			return 13;
		if (SDL_GameControllerGetButton(gc, 0) != 0)
			return 14;
	}
	return 0;
}
#endif
