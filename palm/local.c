#include "local.h"
#include "local_resources.h"
#include "reader.h"

#include <ExpansionMgr.h>
#include <VFSMgr.h>

#define FILES_PER_PAGE 16
#define CARD_NAME_CAPACITY 256

enum card_picker {
	PICK_PAGE,
	PICK_XBEL,
	PICK_UPLOAD
};

static Boolean mounted_volume(UInt16 *volume)
{
	UInt32 version, next = vfsIteratorStart;
	VolumeInfoType info;

	if (FtrGet(sysFileCVFSMgr, vfsFtrIDVersion, &version) != errNone)
		return false;
	while (next != vfsIteratorStop) {
		if (VFSVolumeEnumerate(volume, &next) != errNone)
			break;
		if (VFSVolumeInfo(*volume, &info) == errNone && !(info.attributes & vfsVolumeAttrHidden))
			return true;
	}
	return false;
}

Boolean palm_local_available(void)
{
	UInt16 volume;

	return mounted_volume(&volume);
}

static Boolean path_char(UInt8 value)
{
	return (value >= '0' && value <= '9') || (value >= 'A' && value <= 'Z') ||
	       (value >= 'a' && value <= 'z') || value == '.' || value == '-' ||
	       value == '_' || value == '~' || value == '/';
}

Boolean palm_local_url(const Char *path, Char url[PALM_URL_CAPACITY])
{
	static const Char hex[] = "0123456789ABCDEF";
	UInt16 written = 7;
	UInt8 value;

	if (*path != '/' || path[1] == '/' || path[1] == '\0')
		return false;
	MemMove(url, "file://", written);
	for (; *path; ++path) {
		value = (UInt8)*path;
		if (value < ' ' || value == '\\' || value == 127 || value == ':')
			return false;
		if (path_char(value)) {
			if (written >= PALM_URL_CAPACITY - 1)
				return false;
			url[written++] = (Char)value;
		} else {
			if (written >= PALM_URL_CAPACITY - 3)
				return false;
			url[written++] = '%';
			url[written++] = hex[value >> 4];
			url[written++] = hex[value & 15];
		}
	}
	url[written] = '\0';
	return true;
}

static Int16 hex_value(Char value)
{
	if (value >= '0' && value <= '9')
		return value - '0';
	if (value >= 'a' && value <= 'f')
		return value - 'a' + 10;
	if (value >= 'A' && value <= 'F')
		return value - 'A' + 10;
	return -1;
}

static Boolean local_path(const Char *url, Char path[PALM_URL_CAPACITY])
{
	const Char *cursor;
	UInt16 written = 0;
	UInt8 value;
	Int16 hi, lo;

	if (StrNCaselessCompare(url, "file:///", 8) || url[8] == '/')
		return false;
	for (cursor = url + 7; *cursor && *cursor != '#' && *cursor != '?'; ++cursor) {
		value = (UInt8)*cursor;
		if (value == '%') {
			hi = hex_value(*++cursor);
			if (hi < 0 || (lo = hex_value(*++cursor)) < 0)
				return false;
			value = (UInt8)(hi * 16 + lo);
			if (value == '/')
				return false;
		}
		if (value < ' ' || value == '\\' || value == ':' || value == 127 ||
		    written >= PALM_URL_CAPACITY - 1)
			return false;
		path[written++] = (Char)value;
	}
	path[written] = '\0';
	return written > 1;
}

static void normalise_local_path(Char *path)
{
	Char *source = path + 1;
	Char *target = source;
	Char *segment;
	UInt16 length;

	while (*source) {
		segment = source;
		while (*source && *source != '/')
			++source;
		length = source - segment;
		if (length == 2 && segment[0] == '.' && segment[1] == '.') {
			if (target > path + 1)
				--target;
			while (target > path + 1 && target[-1] != '/')
				--target;
		} else if (length && !(length == 1 && *segment == '.')) {
			MemMove(target, segment, length);
			target += length;
			if (*source)
				*target++ = '/';
		}
		if (*source)
			++source;
	}
	*target = '\0';
}

Boolean palm_local_resolve(const Char *base, const Char *reference, Char output[PALM_URL_CAPACITY])
{
	Char decoded[PALM_URL_CAPACITY];
	const Char *cursor, *part;
	UInt16 prefix, suffix;
	Boolean at_root = *reference == '/';

	if (StrNCaselessCompare(base, "file:///", 8) || !StrNCompare(reference, "//", 2))
		return false;
	if (!StrNCaselessCompare(reference, "file:///", 8)) {
		if (StrLen(reference) >= PALM_URL_CAPACITY || !local_path(reference, decoded))
			return false;
		StrCopy(output, reference);
		return true;
	}
	for (part = reference; *part && *part != '/' && *part != '?' && *part != '#'; ++part)
		if (*part == ':')
			return false;
	cursor = base + 7;
	if (!at_root) {
		while (*cursor && *cursor != '#')
			++cursor;
		if (*reference && *reference != '#') {
			for (cursor = base + 7; *cursor && *cursor != '?' && *cursor != '#'; ++cursor)
				;
			if (*reference != '?')
				while (cursor > base + 7 && cursor[-1] != '/')
					--cursor;
		}
	}
	prefix = cursor - base;
	suffix = StrLen(reference);
	if (prefix + suffix >= PALM_URL_CAPACITY)
		return false;
	MemMove(output, base, prefix);
	MemMove(output + prefix, reference, suffix + 1);
	if (!local_path(output, decoded))
		return false;
	/* Keep fragments and queries in the URL while resolving the card path. */
	for (part = output + 7; *part && *part != '#' && *part != '?'; ++part)
		;
	normalise_local_path(decoded);
	if (*part) {
		Char tail[PALM_URL_CAPACITY];

		StrCopy(tail, part);
		if (!palm_local_url(decoded, output) || StrLen(output) + StrLen(tail) >= PALM_URL_CAPACITY)
			return false;
		StrCat(output, tail);
		return true;
	}
	return palm_local_url(decoded, output);
}

static const Char *file_error(Err result)
{
	switch (result) {
	case vfsErrFileNotFound:
	case vfsErrDirectoryNotFound:
		return "File or folder not found.";
	case vfsErrFileAlreadyExists:
		return "A file with that name already exists.";
	case vfsErrFilePermissionDenied:
		return "The file or card is read-only.";
	case vfsErrIsADirectory:
		return "Select a regular file.";
	case vfsErrVolumeFull:
		return "The card is full.";
	default:
		return "Could not access the file.";
	}
}

static UInt16 source_limit(void)
{
	UInt32 free_bytes, largest_chunk;
	UInt16 index, heap;

	for (index = 0; index < MemNumHeaps(0); ++index) {
		heap = MemHeapID(0, index);
		if (MemHeapDynamic(heap) && MemHeapFreeBytes(heap, &free_bytes, &largest_chunk) == errNone)
			return palm_page_source_limit(free_bytes, largest_chunk);
	}
	return 0;
}

static const Char *file_extension(const Char *path)
{
	const Char *extension = "";

	for (; *path; ++path) {
		if (*path == '/')
			extension = "";
		else if (*path == '.')
			extension = path;
	}
	return extension;
}

static Boolean is_html(const Char *extension)
{
	return !StrCaselessCompare(extension, ".htm") || !StrCaselessCompare(extension, ".html");
}

static Boolean matching_type(const Char *extension, enum palm_http_asset asset)
{
	switch (asset) {
	case PALM_HTTP_PAGE:
		return is_html(extension) || !StrCaselessCompare(extension, ".txt");
	case PALM_HTTP_STYLESHEET:
		return !StrCaselessCompare(extension, ".css");
	case PALM_HTTP_IMAGE:
		return !StrCaselessCompare(extension, ".gif") || !StrCaselessCompare(extension, ".png") ||
		       !StrCaselessCompare(extension, ".jpg") || !StrCaselessCompare(extension, ".jpeg");
	}
	return false;
}

static UInt16 file_limit(enum palm_http_asset asset)
{
	UInt16 limit = source_limit();

	if (asset == PALM_HTTP_STYLESHEET && limit > 12 * 1024)
		return 12 * 1024;
	if (asset == PALM_HTTP_IMAGE && limit > 32768U)
		return 32768U;
	return limit;
}

static Boolean open_card_file(const Char *path, FileRef *file, UInt32 *size,
			      Boolean regular_only, const Char **error)
{
	UInt32 attributes;
	UInt16 volume;
	Err result;

	if (!mounted_volume(&volume)) {
		*error = "No card is mounted.";
		return false;
	}
	result = VFSFileOpen(volume, path, vfsModeRead, file);
	if (result != errNone) {
		*error = file_error(result);
		return false;
	}
	result = VFSFileGetAttributes(*file, &attributes);
	if (result == errNone && ((attributes & vfsFileAttrDirectory) ||
	    (regular_only && (attributes & (vfsFileAttrLink | vfsFileAttrVolumeLabel)))))
		result = vfsErrIsADirectory;
	if (result == errNone)
		result = VFSFileSize(*file, size);
	if (result != errNone) {
		*error = file_error(result);
		VFSFileClose(*file);
		return false;
	}
	return true;
}

static Boolean read_exact(FileRef file, void *target, UInt32 length)
{
	UInt8 *position = target;
	UInt32 chunk, count;
	Err result;

	while (length) {
		chunk = length > 8192UL ? 8192UL : length;
		count = 0;
		result = VFSFileRead(file, chunk, position, &count);
		if (count > chunk || count == 0 ||
		    (result != errNone && (result != vfsErrFileEOF || count != length)))
			return false;
		position += count;
		length -= count;
	}
	return true;
}

static Boolean read_card_file(const Char *path, UInt16 limit, Char **body, UInt16 *length,
			      const Char **error)
{
	UInt32 size;
	FileRef file;
	Char *data = NULL;

	*length = 0;
	if (!open_card_file(path, &file, &size, false, error))
		return false;
	if (size > limit) {
		*length = size < 0xffffUL ? size : 0xffff;
		*error = "The file is too large.";
	} else {
		data = MemPtrNew(size + 1);
		if (!data) {
			*length = size;
			*error = "Not enough memory.";
		} else if (!read_exact(file, data, size)) {
			*error = "Could not read the whole file.";
			MemPtrFree(data);
			data = NULL;
		}
	}
	VFSFileClose(file);
	if (!data)
		return false;
	data[size] = '\0';
	*body = data;
	*length = (UInt16)size;
	return true;
}

Boolean palm_local_read(const Char *url, enum palm_http_asset asset, Char **body,
			UInt16 *length, Boolean *html, const Char **error)
{
	Char path[PALM_URL_CAPACITY];
	const Char *extension;

	if (!local_path(url, path)) {
		*error = "Invalid local file address.";
		return false;
	}
	normalise_local_path(path);
	extension = file_extension(path);
	if (!matching_type(extension, asset)) {
		*error = "Unsupported card file type.";
		return false;
	}
	*html = is_html(extension);
	return read_card_file(path, file_limit(asset), body, length, error);
}

static Boolean is_xbel(const Char *extension)
{
	return !StrCaselessCompare(extension, ".xbel") || !StrCaselessCompare(extension, ".xml");
}

Boolean palm_local_read_xbel(const Char *path, Char **body, UInt16 *length, const Char **error)
{
	return read_card_file(path, 32768U, body, length, error);
}

Boolean palm_local_read_upload(const Char *path, void *destination, UInt32 capacity,
			       UInt32 *length, const Char **error)
{
	FileRef file;
	UInt32 size;
	Boolean ok = false;

	*length = 0;
	if (!path || *path != '/' || path[1] == '/' || path[1] == '\0') {
		*error = "Invalid card file path.";
		return false;
	}
	if (!open_card_file(path, &file, &size, true, error))
		return false;
	if (size > capacity)
		*error = "The upload file is too large.";
	else if (destination && !read_exact(file, destination, size))
		*error = "Could not read the whole upload file.";
	else {
		*length = size;
		ok = true;
	}
	VFSFileClose(file);
	return ok;
}

Boolean palm_local_write(const Char *path, const void *body, UInt16 length, const Char **error)
{
	Char file_path[PALM_URL_CAPACITY], checked[PALM_URL_CAPACITY];
	UInt16 volume;
	FileRef file;
	UInt32 count = 0;
	Err result, closed;

	if (!palm_local_url(path, checked) || !local_path(checked, file_path)) {
		*error = "Enter an absolute card path.";
		return false;
	}
	normalise_local_path(file_path);
	if (!mounted_volume(&volume)) {
		*error = "No card is mounted.";
		return false;
	}
	result = VFSFileCreate(volume, file_path);
	if (result != errNone) {
		*error = file_error(result);
		return false;
	}
	result = VFSFileOpen(volume, file_path, vfsModeWrite, &file);
	if (result == errNone) {
		if (length)
			result = VFSFileWrite(file, length, body, &count);
		closed = VFSFileClose(file);
		if (result == errNone)
			result = closed;
	}
	if (result != errNone || count != length) {
		VFSFileDelete(volume, file_path);
		*error = result == errNone ? "Could not save the whole file." : file_error(result);
		return false;
	}
	return true;
}

struct card_entries {
	Char *names[FILES_PER_PAGE];
	UInt16 count;
	UInt32 next;
};

static Boolean matching_entry(const FileInfoType *entry, enum card_picker picker)
{
	const Char *extension;

	if (entry->attributes & vfsFileAttrVolumeLabel)
		return false;
	if (picker == PICK_UPLOAD)
		return !(entry->attributes & vfsFileAttrLink);
	if (entry->attributes & vfsFileAttrHidden)
		return false;
	if (entry->attributes & vfsFileAttrDirectory)
		return true;
	extension = file_extension(entry->nameP);
	return picker == PICK_XBEL ? is_xbel(extension) : matching_type(extension, PALM_HTTP_PAGE);
}

static Err read_entries(UInt16 volume, const Char *folder, UInt32 start, enum card_picker picker,
			struct card_entries *entries)
{
	Char name[CARD_NAME_CAPACITY];
	FileInfoType info;
	FileRef file;
	Err result;
	UInt32 iterator;

	entries->count = 0;
	entries->next = vfsIteratorStop;
	result = VFSFileOpen(volume, folder, vfsModeRead, &file);
	if (result != errNone)
		return result;

	while (start != vfsIteratorStop) {
		Boolean directory;
		UInt16 length;
		Char *entry;

		iterator = start;
		info.nameP = name;
		info.nameBufLen = sizeof(name);
		result = VFSDirEntryEnumerate(file, &start, &info);
		if (result == vfsErrFileEOF || result == expErrEnumerationEmpty) {
			result = errNone;
			break;
		}
		if (result == vfsErrBufferOverflow && start != iterator)
			continue;
		if (result != errNone)
			break;
		if (!*name || !StrCompare(name, ".") || !StrCompare(name, "..") ||
		    StrChr(name, '/') || !matching_entry(&info, picker))
			continue;
		directory = (info.attributes & vfsFileAttrDirectory) != 0;
		if (entries->count == FILES_PER_PAGE) {
			entries->next = iterator;
			break;
		}
		length = StrLen(name);
		entry = MemPtrNew(length + (directory ? 2 : 1));
		if (!entry) {
			result = memErrNotEnoughSpace;
			break;
		}
		StrCopy(entry, name);
		if (directory)
			StrCat(entry, "/");
		entries->names[entries->count++] = entry;
	}
	VFSFileClose(file);
	return result;
}

static void *file_object(FormType *form, UInt16 id)
{
	return FrmGetObjectPtr(form, FrmGetObjectIndex(form, id));
}

static Boolean choose_file(Char path[PALM_URL_CAPACITY], enum card_picker picker, const Char **error)
{
	/* Older devices have little dynamic heap, so retain only one list page. */
	Char folder[PALM_URL_CAPACITY] = "/";
	UInt32 pages[32], start = vfsIteratorStart;
	UInt16 depth = 0, volume, i, action;
	Int16 selected;
	struct card_entries entries;
	FormType *form, *previous;
	ListType *list;
	FieldType *directory;
	Err result;
	Boolean accepted = false;

	*error = NULL;
	if (!mounted_volume(&volume)) {
		*error = "No card is mounted.";
		return false;
	}
	previous = FrmGetActiveForm();
	form = FrmInitForm(LocalFilesForm);
	if (!form) {
		*error = "Not enough memory.";
		return false;
	}
	if (picker == PICK_XBEL)
		FrmSetTitle(form, "Import Bookmarks");
	else if (picker == PICK_UPLOAD)
		FrmSetTitle(form, "Choose Upload");
	list = file_object(form, LocalFilesList);
	directory = file_object(form, LocalFilesDirectory);
	for (;;) {
		result = read_entries(volume, folder, start, picker, &entries);
		action = LocalFilesCancel;
		selected = noListSelection;
		if (result == errNone) {
			FldSetTextPtr(directory, folder);
			LstSetListChoices(list, entries.names, entries.count);
			if (entries.count)
				LstSetSelection(list, 0);
			CtlSetEnabled(file_object(form, LocalFilesOpen), entries.count != 0);
			CtlSetEnabled(file_object(form, LocalFilesUp), folder[1] != '\0');
			CtlSetEnabled(file_object(form, LocalFilesPrev), depth != 0);
			CtlSetEnabled(file_object(form, LocalFilesNext),
				      entries.next != vfsIteratorStop && depth < sizeof(pages) / sizeof(pages[0]));
			action = FrmDoDialog(form);
			selected = LstGetSelection(list);
			FldSetTextPtr(directory, NULL);
			LstSetListChoices(list, NULL, 0);
		} else {
			*error = result == memErrNotEnoughSpace ? "Not enough memory." : file_error(result);
		}

		if (action == LocalFilesOpen && selected >= 0 && selected < entries.count) {
			const Char *entry = entries.names[selected];
			UInt16 length = StrLen(entry);
			Boolean subfolder = entry[length - 1] == '/';

			if (StrLen(folder) + length >= PALM_URL_CAPACITY) {
				*error = "The card path is too long.";
				action = LocalFilesCancel;
			} else if (subfolder) {
				StrCat(folder, entry);
				start = vfsIteratorStart;
				depth = 0;
			} else {
				StrCopy(path, folder);
				StrCat(path, entry);
				accepted = true;
				action = LocalFilesCancel;
			}
		} else if (action == LocalFilesUp && folder[1]) {
			UInt16 end = StrLen(folder) - 1;

			while (end > 0 && folder[end - 1] != '/')
				--end;
			folder[end] = '\0';
			start = vfsIteratorStart;
			depth = 0;
		} else if (action == LocalFilesPrev && depth) {
			start = pages[--depth];
		} else if (action == LocalFilesNext && entries.next != vfsIteratorStop &&
			   depth < sizeof(pages) / sizeof(pages[0])) {
			pages[depth++] = start;
			start = entries.next;
		} else {
			action = LocalFilesCancel;
		}
		for (i = 0; i < entries.count; ++i)
			MemPtrFree(entries.names[i]);
		if (action == LocalFilesCancel)
			break;
	}
	FrmDeleteForm(form);
	FrmSetActiveForm(previous);
	return accepted;
}

Boolean palm_local_choose(Char path[PALM_URL_CAPACITY], const Char **error)
{
	return choose_file(path, PICK_PAGE, error);
}

Boolean palm_local_choose_xbel(Char path[PALM_URL_CAPACITY], const Char **error)
{
	return choose_file(path, PICK_XBEL, error);
}

Boolean palm_local_choose_upload(Char path[PALM_URL_CAPACITY], const Char **error)
{
	return choose_file(path, PICK_UPLOAD, error);
}
