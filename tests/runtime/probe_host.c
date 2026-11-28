#ifdef FAKE_SDL
int SDL_GL_SetSwapInterval(int interval)
{
	return interval;
}
#else
int SDL_GL_SetSwapInterval(int interval);

int main(void)
{
	return SDL_GL_SetSwapInterval(0);
}
#endif
