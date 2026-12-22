#ifndef PELINKS_CE_BROWSER_SAVE_H
#define PELINKS_CE_BROWSER_SAVE_H

#define CE_DOWNLOAD_LIMIT (16 * 1024 * 1024)

struct ce_download {
	HANDLE file;
	WCHAR path[MAX_PATH];
	WCHAR temporary[MAX_PATH];
	BY_HANDLE_FILE_INFORMATION original;
	int replace_existing;
};

/* A zero-initialised download holds no file. Open returns 1, 0 on cancel or -1 on error. */
int ce_download_open(struct ce_download *download, HWND owner, const char *name);
int ce_download_write(struct ce_download *download, const void *data, DWORD length);
/* Returns 1 when saved, 0 on error and CE_DOWNLOAD_KEPT if the data is only under the temporary name. */
#define CE_DOWNLOAD_KEPT 2
int ce_download_finish(struct ce_download *download);
void ce_download_show_kept(HWND owner, const struct ce_download *download);
void ce_download_cancel(struct ce_download *download);

/* Returns 1 when saved, 0 when cancelled and -1 on an error.
 * The tag goes into the saved copy at the offset. It can be empty. */
int ce_browser_save(HWND owner, const char *name, const void *content, DWORD length,
		    const char *tag, DWORD offset);
int ce_browser_save_named(HWND owner, const WCHAR *title, const WCHAR *filter,
			  const char *name, const void *content, DWORD length);
int ce_browser_open_file(HWND owner, const WCHAR *title, const WCHAR *filter, WCHAR path[MAX_PATH]);

/* Returns 1 when chosen, 0 when cancelled, -1 on error and -2 past the upload limit. */
int ce_browser_upload_pick(HWND owner, char *path, unsigned int capacity);

#endif
