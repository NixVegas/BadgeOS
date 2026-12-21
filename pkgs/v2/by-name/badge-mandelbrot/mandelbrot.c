// SPDX-License-Identifier: GPL-2.0-only
/*
 * One Mandelbrot frame, drawn by one, two or three cores: this program on the A53 and
 * a worker on each C906, which it holds while it runs. A tap or Space moves to the
 * next number of cores. The picture is in memory all three share.
 */
#include <SDL3/SDL.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <sg2k-worker-session.h>
#include "frame.h"

/* Ask the workers for their tiles, draw ours, and collect their counts. */
static bool frame(uint32_t *pixels, const int fd[2], const struct frame_request *job)
{
	unsigned int drawn;

	for (unsigned int id = 1; id < job->workers; id++)
		if (write(fd[id - 1], job, sizeof(*job)) != sizeof(*job))
			return false;
	drawn = draw_share(pixels, job, 0);
	for (unsigned int id = 1; id < job->workers; id++) {
		struct frame_request reply;

		if (sg2k_worker_read(fd[id - 1], &reply, sizeof(reply), 30000) ||
		    reply.magic != FRAME_DONE ||
		    reply.tick != job->tick || reply.width != job->width ||
		    reply.height != job->height || reply.workers != job->workers)
			return false;
		drawn += reply.count;
	}
	return drawn == tile_count(job);
}

struct render_job {
	struct frame_request request;
	uint32_t *pixels;
	int fd[2];
	SDL_AtomicInt done;
	double milliseconds;
};

static int render_job(void *arg)
{
	struct render_job *run = arg;
	Uint64 start = SDL_GetTicksNS();
	bool ok = frame(run->pixels, run->fd, &run->request);

	run->milliseconds = (SDL_GetTicksNS() - start) / 1e6;
	SDL_SetAtomicInt(&run->done, ok ? 1 : -1);
	return ok ? 0 : 1;
}

int main(void)
{
	static const char *const cores[2] = { "c906l", "c906b" };
	struct render_job run = { .request = { .magic = FRAME_START, .workers = 1, .tick = 12 } };
	int session[2];
	int surface;
	int width, height;
	SDL_Window *window;
	SDL_Renderer *draw;
	SDL_Texture *image;
	uint32_t *display;
	volatile uint8_t *owners;
	unsigned int w, h, cols, tiles;
	unsigned int selected = 1;
	unsigned int last_cores = 0;
	double last_ms = 0;
	bool quit = false;
	bool shown[230];
	int result = 0;

	/* Both workers are ours from here until the descriptors close, however we end. */
	for (int i = 0; i < 2; i++) {
		char name[40];

		snprintf(name, sizeof(name), "sophgo/mandelbrot-%s.elf", cores[i]);
		session[i] = sg2k_worker_hold(cores[i], name);
		run.fd[i] = session[i] < 0 ? -1 : sg2k_worker_start(session[i], cores[i]);
		if (run.fd[i] < 0) {
			fprintf(stderr, "badge-mandelbrot: the %s worker is not available\n", cores[i]);
			return 1;
		}
	}
	surface = open("/dev/worker-memory", O_RDWR | O_CLOEXEC);
	if (surface < 0) {
		perror("/dev/worker-memory");
		return 1;
	}
	run.pixels = mmap(NULL, SURFACE_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, surface, 0);
	close(surface);
	if (run.pixels == MAP_FAILED) {
		perror("/dev/worker-memory");
		return 1;
	}

	SDL_SetHint(SDL_HINT_APP_ID, "badge-mandelbrot");
	if (!SDL_Init(SDL_INIT_VIDEO))
		return 1;
	window = SDL_CreateWindow("Mandelbrot", 640, 384, SDL_WINDOW_RESIZABLE);
	draw = window ? SDL_CreateRenderer(window, "software") : NULL;
	if (!draw ||
	    !SDL_SetRenderLogicalPresentation(draw, 276, 160, SDL_LOGICAL_PRESENTATION_LETTERBOX) ||
	    !SDL_GetRenderOutputSize(draw, &width, &height))
		return 1;
	/* Full size where the window has the pixels for it, half size on the panel. */
	run.request.width = width <= 300 ? 276 : 552;
	run.request.height = width <= 300 ? 160 : 320;
	w = run.request.width;
	h = run.request.height;
	cols = (w + TILE_WIDTH - 1) / TILE_WIDTH;
	tiles = tile_count(&run.request);
	owners = (volatile uint8_t *)run.pixels + OWNER_OFFSET;
	display = SDL_malloc(w * h * sizeof(*display));
	image = SDL_CreateTexture(draw, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
	if (!display || !image || !SDL_SetTextureScaleMode(image, SDL_SCALEMODE_NEAREST))
		return 1;
	SDL_HideCursor();

	while (!quit) {
		SDL_Thread *thread;

		run.request.tick = selected == last_cores ? (run.request.tick + 6) % 48 : 12;
		run.request.workers = selected;
		memset((void *)owners, 255, tiles);
		memset(shown, 0, sizeof(shown));
		for (unsigned int i = 0; i < w * h; i++)
			display[i] = 0xff1b2430;
		frame_fence();
		SDL_SetAtomicInt(&run.done, 0);
		thread = SDL_CreateThread(render_job, "Mandelbrot", &run);
		if (!thread) {
			result = 1;
			break;
		}
		/* Show each tile as its core finishes it. */
		do {
			SDL_Event e;
			char label[48];
			SDL_FRect panel = { 2, 2, 128, 34 };

			while (SDL_PollEvent(&e)) {
				if (e.type == SDL_EVENT_QUIT ||
				    (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE))
					quit = true;
				if ((e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
				     e.button.button == SDL_BUTTON_LEFT) ||
				    (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_SPACE &&
				     !e.key.repeat))
					selected = selected % 3 + 1;
			}
			for (unsigned int t = 0; t < tiles; t++) {
				unsigned int x, y, length;

				if (shown[t] || owners[t] >= run.request.workers)
					continue;
				frame_fence();
				x = t % cols * TILE_WIDTH;
				y = t / cols * TILE_HEIGHT;
				length = w - x < TILE_WIDTH ? w - x : TILE_WIDTH;
				for (unsigned int row = y; row < y + TILE_HEIGHT; row++)
					memcpy(display + row * w + x, run.pixels + row * w + x,
					       length * sizeof(*display));
				shown[t] = true;
			}
			if (!SDL_UpdateTexture(image, NULL, display, w * sizeof(*display))) {
				result = 1;
				quit = true;
				break;
			}
			SDL_SetRenderDrawColor(draw, 15, 25, 35, 255);
			SDL_RenderClear(draw);
			SDL_RenderTexture(draw, image, NULL, NULL);
			SDL_RenderFillRect(draw, &panel);
			SDL_SetRenderDrawColor(draw, 242, 246, 241, 255);
			snprintf(label, sizeof(label), "%u core%s   Tap", run.request.workers,
				 run.request.workers == 1 ? "" : "s");
			SDL_RenderDebugText(draw, 5, 5, label);
			if (last_cores == run.request.workers) {
				snprintf(label, sizeof(label), "%.0f ms", last_ms);
				SDL_SetRenderScale(draw, 2, 2);
				SDL_RenderDebugText(draw, 3, 8, label);
				SDL_SetRenderScale(draw, 1, 1);
			}
			if (!SDL_RenderPresent(draw)) {
				result = 1;
				quit = true;
				break;
			}
			SDL_Delay(60);
		} while (!quit && !SDL_GetAtomicInt(&run.done));
		SDL_WaitThread(thread, NULL);
		if (SDL_GetAtomicInt(&run.done) != 1) {
			fputs("badge-mandelbrot: a worker did not finish its tiles\n", stderr);
			result = 1;
			break;
		}
		last_ms = run.milliseconds;
		last_cores = run.request.workers;
	}
	SDL_free(display);
	SDL_DestroyTexture(image);
	SDL_DestroyRenderer(draw);
	SDL_DestroyWindow(window);
	SDL_Quit();
	return result;
}
