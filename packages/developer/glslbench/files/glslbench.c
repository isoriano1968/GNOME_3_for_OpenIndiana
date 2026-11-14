/*
 * glslbench - run Shadertoy-style GLSL shaders locally and measure them.
 *
 * Copyright 2026 Ignacio Soriano
 * SPDX-License-Identifier: MIT
 *
 * The window title shows the frame rate of the last second.
 *
 * Usage: glslbench [--size WxH] [--seconds N] [--no-vsync] [--finish] FILE.conf
 *
 * FILE.conf describes the passes, in execution order; the last one draws to
 * the window ("Image"), every other one renders into its own RGBA32F
 * ping-pong buffer that later passes (and itself, one frame late) can read:
 *
 *   pass bufferA bufferA.glsl
 *   ch 0 noise 256 mipmap repeat      # procedural RGBA noise, 256x256
 *   ch 3 buffer bufferA linear clamp  # own previous frame
 *   pass image image.glsl
 *   ch 0 buffer bufferA linear clamp
 *
 * Shader files contain Shadertoy code (mainImage); glslbench adds the
 * #version line, the uniforms (iResolution, iTime, iTimeDelta, iFrame,
 * iFrameRate, iMouse, iDate, iChannelTime, iChannelResolution, iChannel0-3)
 * and main(). Paths in the .conf are relative to the .conf file.
 *
 * The noise textures follow Shadertoy's RGBA noise convention: G at (x,y) is
 * R at (x-37, y-17), which shaders use for cheap 3D value noise. They are
 * generated from a fixed seed, so every run and every machine renders the
 * same image.
 */

#include <epoxy/gl.h>
#include <epoxy/glx.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include <errno.h>
#include <float.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAXPASS	8
#define NCHAN	4

enum chtype { CH_NONE, CH_NOISE, CH_BUFFER };

struct channel {
	enum chtype	type;
	int		size;		/* CH_NOISE */
	char		buf[32];	/* CH_BUFFER: pass name */
	int		bufidx;
	int		mipmap, linear, repeat;
	GLuint		tex;		/* CH_NOISE */
};

struct pass {
	char		name[32];
	char		file[1024];
	struct channel	ch[NCHAN];
	GLuint		prog;
	GLuint		tex[2], fbo[2];	/* ping-pong; unused for the last pass */
	int		cur;		/* tex[cur] holds the latest frame */
	GLint		u_res, u_time, u_dt, u_frame, u_rate, u_mouse, u_date;
	GLint		u_chtime, u_chres, u_ch[NCHAN];
};

static struct pass passes[MAXPASS];
static int npass;
static int width = 1280, height = 720;

static void
die(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	fputs("glslbench: ", stderr);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(1);
}

static char *
readfile(const char *path)
{
	FILE *f = fopen(path, "r");
	char *s;
	long n;

	if (f == NULL)
		die("%s: %s", path, strerror(errno));
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	rewind(f);
	if ((s = malloc(n + 1)) == NULL || fread(s, 1, n, f) != (size_t)n)
		die("%s: read error", path);
	s[n] = '\0';
	fclose(f);
	return (s);
}

static void
parseconf(const char *conf)
{
	char *text = readfile(conf), *line, *save = NULL;
	char dir[1024];
	const char *slash = strrchr(conf, '/');
	int lineno = 0;

	snprintf(dir, sizeof (dir), "%.*s",
	    slash ? (int)(slash - conf + 1) : 0, conf);
	for (line = strtok_r(text, "\n", &save); line != NULL;
	    line = strtok_r(NULL, "\n", &save)) {
		char a[64], b[1024], c[32], d[32], e[32];
		int n, idx;

		lineno++;
		if (strchr(line, '#') != NULL)
			*strchr(line, '#') = '\0';
		n = sscanf(line, "%63s %1023s %31s %31s %31s", a, b, c, d, e);
		if (n <= 0)
			continue;
		if (strcmp(a, "pass") == 0 && n == 3) {
			struct pass *p;

			if (npass == MAXPASS)
				die("%s:%d: too many passes", conf, lineno);
			p = &passes[npass++];
			snprintf(p->name, sizeof (p->name), "%.31s", b);
			if (snprintf(p->file, sizeof (p->file), "%.990s%.31s",
			    c[0] == '/' ? "" : dir, c) >= (int)sizeof (p->file))
				die("%s:%d: path too long", conf, lineno);
		} else if (strcmp(a, "ch") == 0 && npass > 0 &&
		    sscanf(line, "ch %d %63s %1023s %31s %31s", &idx, a, b, c,
		    d) == 5 && idx >= 0 && idx < NCHAN) {
			struct channel *ch = &passes[npass - 1].ch[idx];

			if (strcmp(a, "noise") == 0) {
				ch->type = CH_NOISE;
				ch->size = atoi(b);
				if (ch->size < 1 || (ch->size & (ch->size - 1)))
					die("%s:%d: size must be a power of 2",
					    conf, lineno);
			} else if (strcmp(a, "buffer") == 0) {
				ch->type = CH_BUFFER;
				snprintf(ch->buf, sizeof (ch->buf), "%.31s", b);
			} else {
				die("%s:%d: unknown input %s", conf, lineno, a);
			}
			ch->mipmap = strcmp(c, "mipmap") == 0;
			ch->linear = ch->mipmap || strcmp(c, "linear") == 0;
			ch->repeat = strcmp(d, "repeat") == 0;
		} else {
			die("%s:%d: syntax error", conf, lineno);
		}
	}
	if (npass == 0)
		die("%s: no pass", conf);
	for (int i = 0; i < npass; i++) {
		for (int c = 0; c < NCHAN; c++) {
			struct channel *ch = &passes[i].ch[c];
			int j;

			if (ch->type != CH_BUFFER)
				continue;
			for (j = 0; j < npass - 1; j++)
				if (strcmp(passes[j].name, ch->buf) == 0)
					break;
			if (j == npass - 1)
				die("%s: pass %s reads unknown buffer %s",
				    conf, passes[i].name, ch->buf);
			ch->bufidx = j;
		}
	}
	free(text);
}

/* xorshift32, fixed seed per texture: identical noise on every machine */
static uint32_t
rnd(uint32_t *s)
{
	*s ^= *s << 13;
	*s ^= *s >> 17;
	*s ^= *s << 5;
	return (*s);
}

static GLuint
noisetex(int size, uint32_t seed, struct channel *ch)
{
	unsigned char *px = malloc((size_t)size * size * 4);
	uint32_t s = seed;
	GLuint tex;

	for (int i = 0; i < size * size; i++) {
		px[i * 4 + 0] = rnd(&s) >> 24;
		px[i * 4 + 2] = rnd(&s) >> 24;
		px[i * 4 + 3] = rnd(&s) >> 24;
	}
	/* Shadertoy convention: G(x,y) = R(x-37, y-17) */
	for (int y = 0; y < size; y++)
		for (int x = 0; x < size; x++) {
			int sx = (x - 37 + 64 * size) % size;
			int sy = (y - 17 + 64 * size) % size;

			px[(y * size + x) * 4 + 1] = px[(sy * size + sx) * 4];
		}
	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size, size, 0, GL_RGBA,
	    GL_UNSIGNED_BYTE, px);
	if (ch->mipmap)
		glGenerateMipmap(GL_TEXTURE_2D);
	free(px);
	return (tex);
}

static void
sampler(const struct channel *ch)
{
	GLint wrap = ch->repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;

	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
	    ch->mipmap ? GL_LINEAR_MIPMAP_LINEAR :
	    ch->linear ? GL_LINEAR : GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
	    ch->linear ? GL_LINEAR : GL_NEAREST);
}

static GLuint
compile(GLenum type, const char *const *src, int nsrc, const char *what)
{
	GLuint sh = glCreateShader(type);
	GLint ok;

	glShaderSource(sh, nsrc, src, NULL);
	glCompileShader(sh);
	glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[8192];

		glGetShaderInfoLog(sh, sizeof (log), NULL, log);
		die("%s: compile error:\n%s", what, log);
	}
	return (sh);
}

static const char *vsrc =
    "#version 330 core\n"
    "void main() {\n"
    "    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
    "    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char *prologue =
    "#version 330 core\n"
    "uniform vec3 iResolution;\n"
    "uniform float iTime;\n"
    "uniform float iTimeDelta;\n"
    "uniform float iFrameRate;\n"
    "uniform int iFrame;\n"
    "uniform vec4 iMouse;\n"
    "uniform vec4 iDate;\n"
    "uniform float iChannelTime[4];\n"
    "uniform vec3 iChannelResolution[4];\n"
    "uniform sampler2D iChannel0;\n"
    "uniform sampler2D iChannel1;\n"
    "uniform sampler2D iChannel2;\n"
    "uniform sampler2D iChannel3;\n"
    "out vec4 glslbench_FragColor;\n"
    "#line 1\n";

static const char *epilogue =
    "\nvoid main() {\n"
    "    vec4 c = vec4(0.0);\n"
    "    mainImage(c, gl_FragCoord.xy);\n"
    "    glslbench_FragColor = c;\n"
    "}\n";

static void
setuppass(struct pass *p, GLuint vs, int last, uint32_t seed)
{
	char *body = readfile(p->file);
	const char *src[3] = { prologue, body, epilogue };
	GLuint fs = compile(GL_FRAGMENT_SHADER, src, 3, p->file);
	GLint ok;
	char name[16];

	p->prog = glCreateProgram();
	glAttachShader(p->prog, vs);
	glAttachShader(p->prog, fs);
	glLinkProgram(p->prog);
	glGetProgramiv(p->prog, GL_LINK_STATUS, &ok);
	if (!ok)
		die("%s: link error", p->file);
	glDeleteShader(fs);
	free(body);

	p->u_res = glGetUniformLocation(p->prog, "iResolution");
	p->u_time = glGetUniformLocation(p->prog, "iTime");
	p->u_dt = glGetUniformLocation(p->prog, "iTimeDelta");
	p->u_rate = glGetUniformLocation(p->prog, "iFrameRate");
	p->u_frame = glGetUniformLocation(p->prog, "iFrame");
	p->u_mouse = glGetUniformLocation(p->prog, "iMouse");
	p->u_date = glGetUniformLocation(p->prog, "iDate");
	p->u_chtime = glGetUniformLocation(p->prog, "iChannelTime");
	p->u_chres = glGetUniformLocation(p->prog, "iChannelResolution");
	for (int c = 0; c < NCHAN; c++) {
		snprintf(name, sizeof (name), "iChannel%d", c);
		p->u_ch[c] = glGetUniformLocation(p->prog, name);
		if (p->ch[c].type == CH_NOISE)
			p->ch[c].tex = noisetex(p->ch[c].size, seed + c * 7919,
			    &p->ch[c]);
	}
	if (last)
		return;
	glGenTextures(2, p->tex);
	glGenFramebuffers(2, p->fbo);
	for (int i = 0; i < 2; i++) {
		static const float zero[4] = { 0, 0, 0, 0 };

		glBindTexture(GL_TEXTURE_2D, p->tex[i]);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, width, height, 0,
		    GL_RGBA, GL_FLOAT, NULL);
		glBindFramebuffer(GL_FRAMEBUFFER, p->fbo[i]);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
		    GL_TEXTURE_2D, p->tex[i], 0);
		if (glCheckFramebufferStatus(GL_FRAMEBUFFER) !=
		    GL_FRAMEBUFFER_COMPLETE)
			die("%s: RGBA32F framebuffer not complete", p->name);
		glClearBufferfv(GL_COLOR, 0, zero);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static void
drawpass(struct pass *p, int last, float t, float dt, int frame, float fps)
{
	float chres[NCHAN * 3] = { 0 }, chtime[NCHAN] = { 0 };
	time_t now = time(NULL);
	struct tm tm;
	int target = last ? -1 : 1 - p->cur;

	localtime_r(&now, &tm);
	glBindFramebuffer(GL_FRAMEBUFFER, last ? 0 : p->fbo[target]);
	glViewport(0, 0, width, height);
	glUseProgram(p->prog);
	for (int c = 0; c < NCHAN; c++) {
		struct channel *ch = &p->ch[c];

		glActiveTexture(GL_TEXTURE0 + c);
		if (ch->type == CH_NOISE) {
			glBindTexture(GL_TEXTURE_2D, ch->tex);
			chres[c * 3] = chres[c * 3 + 1] = ch->size;
		} else if (ch->type == CH_BUFFER) {
			struct pass *src = &passes[ch->bufidx];

			/* latest frame: for itself that is the previous one */
			glBindTexture(GL_TEXTURE_2D, src->tex[src->cur]);
			chres[c * 3] = width;
			chres[c * 3 + 1] = height;
		} else {
			glBindTexture(GL_TEXTURE_2D, 0);
			continue;
		}
		chres[c * 3 + 2] = 1.0f;
		sampler(ch);
		glUniform1i(p->u_ch[c], c);
	}
	glUniform3f(p->u_res, width, height, 1.0f);
	glUniform1f(p->u_time, t);
	glUniform1f(p->u_dt, dt);
	glUniform1f(p->u_rate, fps);
	glUniform1i(p->u_frame, frame);
	glUniform4f(p->u_mouse, 0, 0, 0, 0);
	glUniform4f(p->u_date, tm.tm_year + 1900, tm.tm_mon, tm.tm_mday,
	    tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec);
	glUniform1fv(p->u_chtime, NCHAN, chtime);
	glUniform3fv(p->u_chres, NCHAN, chres);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	if (!last)
		p->cur = target;
}

static double
now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (ts.tv_sec + ts.tv_nsec / 1e9);
}

static void
usage(void)
{
	fprintf(stderr, "usage: glslbench [--size WxH] [--seconds N] "
	    "[--no-vsync] [--finish] FILE.conf\n");
	exit(2);
}

int
main(int argc, char **argv)
{
	double seconds = 0, t0, last, tprint;
	int novsync = 0, finish = 0, frame = 0, framesec = 0;
	double mindt = DBL_MAX, maxdt = 0;
	const char *conf = NULL;
	Display *dpy;
	Window win;
	Atom wmdel;
	GLXFBConfig *cfgs;
	GLXContext ctx;
	GLuint vs, vao;
	int ncfg;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
			if (sscanf(argv[++i], "%dx%d", &width, &height) != 2 ||
			    width < 1 || height < 1)
				usage();
		} else if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
			seconds = atof(argv[++i]);
		} else if (strcmp(argv[i], "--no-vsync") == 0) {
			novsync = 1;
		} else if (strcmp(argv[i], "--finish") == 0) {
			finish = 1;
		} else if (argv[i][0] != '-' && conf == NULL) {
			conf = argv[i];
		} else {
			usage();
		}
	}
	if (conf == NULL)
		usage();
	parseconf(conf);

	if ((dpy = XOpenDisplay(NULL)) == NULL)
		die("cannot open display %s", XDisplayName(NULL));
	{
		static const int fbattr[] = {
			GLX_X_RENDERABLE, True, GLX_DRAWABLE_TYPE,
			GLX_WINDOW_BIT, GLX_RENDER_TYPE, GLX_RGBA_BIT,
			GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8,
			GLX_DOUBLEBUFFER, True, None
		};
		static const int ctxattr[] = {
			GLX_CONTEXT_MAJOR_VERSION_ARB, 3,
			GLX_CONTEXT_MINOR_VERSION_ARB, 3,
			GLX_CONTEXT_PROFILE_MASK_ARB,
			GLX_CONTEXT_CORE_PROFILE_BIT_ARB, None
		};
		XVisualInfo *vi;
		XSetWindowAttributes swa;
		XSizeHints hints;

		cfgs = glXChooseFBConfig(dpy, DefaultScreen(dpy), fbattr,
		    &ncfg);
		if (cfgs == NULL || ncfg == 0)
			die("no suitable GLX framebuffer configuration");
		vi = glXGetVisualFromFBConfig(dpy, cfgs[0]);
		swa.colormap = XCreateColormap(dpy, RootWindow(dpy,
		    vi->screen), vi->visual, AllocNone);
		swa.event_mask = StructureNotifyMask | KeyPressMask;
		win = XCreateWindow(dpy, RootWindow(dpy, vi->screen), 0, 0,
		    width, height, 0, vi->depth, InputOutput, vi->visual,
		    CWColormap | CWEventMask, &swa);
		/* fixed size: the buffers and the measurement depend on it */
		hints.flags = PMinSize | PMaxSize;
		hints.min_width = hints.max_width = width;
		hints.min_height = hints.max_height = height;
		XSetWMNormalHints(dpy, win, &hints);
		XStoreName(dpy, win, "glslbench");
		wmdel = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
		XSetWMProtocols(dpy, win, &wmdel, 1);
		XMapWindow(dpy, win);
		if (!epoxy_has_glx_extension(dpy, DefaultScreen(dpy),
		    "GLX_ARB_create_context_profile"))
			die("GLX_ARB_create_context_profile missing");
		ctx = glXCreateContextAttribsARB(dpy, cfgs[0], NULL, True,
		    ctxattr);
		if (ctx == NULL)
			die("cannot create an OpenGL 3.3 core context");
		glXMakeCurrent(dpy, win, ctx);
		XFree(vi);
	}
	if (novsync) {
		if (epoxy_has_glx_extension(dpy, DefaultScreen(dpy),
		    "GLX_EXT_swap_control"))
			glXSwapIntervalEXT(dpy, win, 0);
		else if (epoxy_has_glx_extension(dpy, DefaultScreen(dpy),
		    "GLX_MESA_swap_control"))
			glXSwapIntervalMESA(0);
		else
			fprintf(stderr, "glslbench: cannot turn vsync off\n");
	}
	printf("renderer: %s\nversion:  %s\nsize:     %dx%d, vsync %s%s\n",
	    glGetString(GL_RENDERER), glGetString(GL_VERSION), width, height,
	    novsync ? "off" : "on", finish ? ", glFinish per frame" : "");

	vs = compile(GL_VERTEX_SHADER, &vsrc, 1, "vertex shader");
	glGenVertexArrays(1, &vao);
	glBindVertexArray(vao);
	for (int i = 0; i < npass; i++)
		setuppass(&passes[i], vs, i == npass - 1, 0x9e3779b9u + i);

	t0 = last = tprint = now();
	for (;;) {
		double tnow, dt;

		while (XPending(dpy)) {
			XEvent ev;

			XNextEvent(dpy, &ev);
			if ((ev.type == ClientMessage &&
			    (Atom)ev.xclient.data.l[0] == wmdel) ||
			    (ev.type == KeyPress &&
			    XLookupKeysym(&ev.xkey, 0) == XK_Escape))
				goto done;
		}
		tnow = now();
		dt = tnow - last;
		for (int i = 0; i < npass; i++)
			drawpass(&passes[i], i == npass - 1, tnow - t0,
			    frame ? dt : 0, frame, dt > 0 ? 1 / dt : 0);
		glXSwapBuffers(dpy, win);
		if (finish)
			glFinish();
		tnow = now();
		dt = tnow - last;
		last = tnow;
		if (frame > 0) {	/* frame 0 includes shader warm-up */
			if (dt < mindt)
				mindt = dt;
			if (dt > maxdt)
				maxdt = dt;
		}
		frame++;
		framesec++;
		if (tnow - tprint >= 1.0) {
			char title[64];
			double fps = framesec / (tnow - tprint);

			fprintf(stderr, "%6.1f s  %6.2f fps\n", tnow - t0, fps);
			snprintf(title, sizeof (title), "glslbench - %.1f fps",
			    fps);
			XStoreName(dpy, win, title);
			framesec = 0;
			tprint = tnow;
		}
		if (seconds > 0 && tnow - t0 >= seconds)
			break;
	}
done:
	{
		double total = last - t0;

		printf("frames:   %d in %.2f s\n", frame, total);
		if (frame > 1 && total > 0)
			printf("fps:      avg %.2f, min %.2f, max %.2f "
			    "(frame time %.1f-%.1f ms)\n", frame / total,
			    1 / maxdt, 1 / mindt, mindt * 1e3, maxdt * 1e3);
	}
	glXMakeCurrent(dpy, None, NULL);
	glXDestroyContext(dpy, ctx);
	XDestroyWindow(dpy, win);
	XCloseDisplay(dpy);
	return (0);
}
