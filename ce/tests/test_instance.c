#include "../browser_instance.c"
#include "test.h"

/* The windows in the test, and what each keeps in GWL_USERDATA. */
static char windows[2];
#define FIRST ((HWND)&windows[1])
static LONG user_data[2];
static WCHAR received[32];
static int sent, silent;
/* A copy that closes while it is asked. */
static HANDLE closing;

LONG GetWindowLong(HWND window, int index) { return user_data[(char *)window - windows]; }

LONG SetWindowLong(HWND window, int index, LONG value)
{
	user_data[(char *)window - windows] = value;
	return 0;
}

LRESULT SendMessage(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	++sent;
	CHECK(window == FIRST && message == WM_COPYDATA);
	if (closing) {
		CloseHandle(closing);
		closing = NULL;
		return 0;
	}
	return silent ? 0 : ce_instance_address((const COPYDATASTRUCT *)lparam, received, 32);
}

static HANDLE hold(unsigned int index)
{
	HANDLE file = CreateFile(lock_paths[index], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);

	CHECK(file != INVALID_HANDLE_VALUE);
	return file;
}

/* Starts another copy while the first one, holding this lock, runs. */
static int second(HANDLE first, const WCHAR *address)
{
	int started;

	running = NULL;
	started = ce_instance_claim(address);
	CHECK(started || !running);
	if (!started)
		running = first;
	return started;
}

static void start_first(void)
{
	CHECK(ce_instance_claim(L"") && running);
	ce_instance_ready(FIRST);
}

int main(void)
{
	HANDLE first, viewer;

	/* The second copy leaves while the first one starts, and hands over its address later. */
	CHECK(ce_instance_claim(L"") && running);
	CHECK(!second(running, L"a.example") && !sent);
	ce_instance_ready(FIRST);
	CHECK(!second(running, L"a.example") && sent == 1);
	CHECK(!memcmp(received, L"a.example", 10 * sizeof(WCHAR)));
	/* One without an address leaves the waiting one alone. */
	CHECK(!second(running, L"") && received[0] == 'a');

	/* Another program has the file open after pElinks closed. */
	ce_instance_release();
	viewer = hold(0);
	sent = 0;
	start_first();
	CHECK(!sent);
	/* The file it has open doesn't let a second copy in, and neither does closing it. */
	CHECK(!second(running, L"") && sent == 1);
	CloseHandle(viewer);
	CHECK(!second(running, L"") && sent == 2);
	ce_instance_release();

	/* After a crash the old handle is dead or another program's. */
	start_first();
	CloseHandle(running);
	running = NULL;
	user_data[1] = 0;
	viewer = hold(0);
	sent = 0;
	CHECK(ce_instance_claim(L"") && !sent);
	ce_instance_release();
	/* It still has the mark but doesn't answer. */
	user_data[1] = (LONG)LAUNCH_MAGIC;
	silent = 1;
	CHECK(ce_instance_claim(L"") && sent);
	silent = 0;
	ce_instance_release();
	CloseHandle(viewer);

	/* A copy that closes while it is asked makes room for the new one. */
	start_first();
	first = closing = running;
	CHECK(second(first, L"") && running);
	ce_instance_release();

	CHECK(!ce_instance_address(&(COPYDATASTRUCT){ 1, 4, L"x" }, received, 32));
	return PASSED();
}
