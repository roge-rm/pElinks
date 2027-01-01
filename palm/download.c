#include "download.h"
#include "http.h"

#include <VFSMgr.h>
#include <FileStream.h>
#include <ExgMgr.h>

#define TEMP_NAME "PE000000.TMP"
#define TEMP_ATTEMPTS 64

struct palm_download {
	UInt16 volume;
	FileHand stream;
	FileRef file;
	Boolean temporary_exists;
	Boolean finished;
	const Char *error;
	Char temporary[PALM_URL_CAPACITY];
	Char name[PALM_URL_CAPACITY];
};

static Boolean card_volume(UInt16 *volume, const Char **error)
{
	UInt32 version, next = vfsIteratorStart;
	VolumeInfoType info;

	if (FtrGet(sysFileCVFSMgr, vfsFtrIDVersion, &version) == errNone) {
		while (next != vfsIteratorStop) {
			if (VFSVolumeEnumerate(volume, &next) != errNone)
				break;
			if (VFSVolumeInfo(*volume, &info) != errNone || (info.attributes & vfsVolumeAttrHidden))
				continue;
			if (!(info.attributes & vfsVolumeAttrReadOnly))
				return true;
			*error = "The card is read-only.";
			return false;
		}
	}
	*error = "No card is mounted.";
	return false;
}

static const Char *card_error(Err error)
{
	switch (error) {
	case vfsErrFileAlreadyExists:
	case vfsErrIsADirectory:
		return "That card path already exists.";
	case vfsErrNotADirectory:
	case vfsErrDirectoryNotFound:
		return "The card folder does not exist.";
	case vfsErrBadName:
		return "Invalid card file name.";
	case vfsErrFilePermissionDenied:
		return "The card is read-only.";
	case vfsErrVolumeFull:
		return "The card is full.";
	case vfsErrVolumeBadRef:
		return "The card was removed.";
	default:
		return "Could not save the download.";
	}
}

static const Char *file_name(const Char *path)
{
	const Char *start = path;
	const Char *name = NULL;
	UInt8 value;

	if (!path || *path != '/' || path[1] == '/')
		return NULL;
	for (; *path; ++path) {
		value = (UInt8)*path;
		if (path - start >= PALM_URL_CAPACITY - 1 || value < ' ' || value == 127 ||
		    StrChr("\\:*?\"<>|", value))
			return NULL;
		if (value == '/')
			name = path + 1;
	}
	if (!name || !*name || *name == ' ' || path[-1] == ' ' || path[-1] == '.')
		return NULL;
	return name;
}

static void discard_file(struct palm_download *download)
{
	if (download->file != vfsInvalidFileRef) {
		VFSFileClose(download->file);
		download->file = vfsInvalidFileRef;
	}
	if (download->temporary_exists &&
	    VFSFileDelete(download->volume, download->temporary) == errNone)
		download->temporary_exists = false;
}

static Boolean download_failed(struct palm_download *download, const Char *message,
			       const Char **error)
{
	download->error = *error = message;
	discard_file(download);
	return false;
}

static Err make_temporary(struct palm_download *download, UInt16 folder_length)
{
	static const Char hex[] = "0123456789ABCDEF";
	Char *name = download->temporary + folder_length;
	UInt32 ticks = TimGetTicks();
	UInt16 attempt, digit;
	Err error;

	StrCopy(name, TEMP_NAME);
	for (attempt = 0; attempt < TEMP_ATTEMPTS; ++attempt) {
		UInt32 suffix = ticks + attempt;

		for (digit = 0; digit < 6; ++digit) {
			name[7 - digit] = hex[suffix & 15];
			suffix >>= 4;
		}
		if (StrCaselessCompare(name, download->name) == 0)
			continue;
		error = VFSFileCreate(download->volume, download->temporary);
		if (error != vfsErrFileAlreadyExists)
			return error;
	}
	return vfsErrFileAlreadyExists;
}

static struct palm_download *open_install(const Char **error)
{
	struct palm_download *download = MemPtrNew(sizeof(*download));
	Err result;

	if (!download) {
		*error = "Not enough memory.";
		return NULL;
	}
	MemSet(download, sizeof(*download), 0);
	download->stream = FileOpen(0, "pElinks download", 0, 'pEln',
		fileModeReadWrite | fileModeTemporary | fileModeDontOverwrite, &result);
	if (!download->stream) {
		MemPtrFree(download);
		*error = "Cannot create temporary file.";
		return NULL;
	}
	return download;
}

static Err read_database(void *data, UInt32 *size, void *context)
{
	Err result;
	Int32 count = FileRead((FileHand)context, data, 1, *size, &result);

	*size = count > 0 ? count : 0;
	return result == fileErrEOF ? errNone : result;
}

static Boolean keep_existing(const Char *name, UInt16 version, UInt16 card, LocalID id, void *context)
{
	return false;
}

static Boolean install_database(FileHand stream, const Char **message)
{
	Char header[78];
	Boolean reset = false;
	LocalID id = 0;
	Err result;

	/* A Palm database starts with a 32-byte name and a fixed header. */
	*message = "Invalid Palm database.";
	if (FileSeek(stream, 0, fileOriginBeginning) ||
	    FileRead(stream, header, 1, sizeof(header), &result) != sizeof(header) ||
	    !header[0] || header[31] || FileSeek(stream, 0, fileOriginBeginning))
		return false;
	if (DmFindDatabase(0, header)) {
		*message = "Already installed.";
		return false;
	}
	if (ExgDBRead(read_database, keep_existing, stream, &id, 0, &reset, true) || !id) {
		*message = "Could not install database.";
		return false;
	}
	*message = reset ? "Installed. Reset required." : "Installed.";
	return true;
}

struct palm_download *palm_download_open(const Char *path, const Char **error)
{
	const Char *name;
	struct palm_download *download;
	UInt16 volume;
	FileRef existing;
	Err result;

	*error = NULL;
	if (!path)
		return open_install(error);
	name = file_name(path);
	if (!name || (UInt32)(name - path) + sizeof(TEMP_NAME) > PALM_URL_CAPACITY) {
		*error = "Enter a valid absolute card path.";
		return NULL;
	}
	if (!card_volume(&volume, error))
		return NULL;

	result = VFSFileOpen(volume, path, vfsModeRead, &existing);
	if (result == errNone) {
		VFSFileClose(existing);
		result = vfsErrFileAlreadyExists;
	}
	if (result != vfsErrFileNotFound) {
		*error = card_error(result);
		return NULL;
	}

	download = MemPtrNew(sizeof(*download));
	if (!download) {
		*error = "Not enough memory.";
		return NULL;
	}
	MemSet(download, sizeof(*download), 0);
	download->volume = volume;
	MemMove(download->temporary, path, name - path);
	StrCopy(download->name, name);

	result = make_temporary(download, name - path);
	if (result == errNone) {
		download->temporary_exists = true;
		result = VFSFileOpen(volume, download->temporary, vfsModeWrite, &download->file);
	}
	if (result != errNone) {
		*error = card_error(result);
		palm_download_close(download);
		return NULL;
	}
	return download;
}

Boolean palm_download_write(struct palm_download *download, const void *data, UInt16 length,
			    const Char **error)
{
	const UInt8 *bytes = data;
	UInt32 written;
	Err result;

	if (download->stream) {
		if (FileWrite(download->stream, data, 1, length, &result) == length && !result)
			return true;
		*error = "Cannot write to memory.";
		return false;
	}
	if (download->file == vfsInvalidFileRef) {
		*error = download->error ? download->error : "The download file is closed.";
		return false;
	}
	while (length) {
		written = 0;
		result = VFSFileWrite(download->file, length, bytes, &written);
		if (result != errNone || written == 0 || written > length)
			return download_failed(download, card_error(result), error);
		bytes += written;
		length -= (UInt16)written;
	}
	return true;
}

Boolean palm_download_finish(struct palm_download *download, const Char **error)
{
	Err result;

	if (download->finished)
		return true;
	if (download->stream) {
		download->finished = install_database(download->stream, error);
		return download->finished;
	}
	if (download->file == vfsInvalidFileRef) {
		*error = download->error ? download->error : "The download file is closed.";
		return false;
	}
	result = VFSFileClose(download->file);
	download->file = vfsInvalidFileRef;
	if (result != errNone)
		return download_failed(download, card_error(result), error);

	result = VFSFileRename(download->volume, download->temporary, download->name);
	if (result != errNone)
		return download_failed(download, card_error(result), error);
	download->temporary_exists = false;
	download->finished = true;
	return true;
}

void palm_download_close(struct palm_download *download)
{
	if (download) {
		if (download->stream)
			FileClose(download->stream);
		else
			discard_file(download);
		MemPtrFree(download);
	}
}
