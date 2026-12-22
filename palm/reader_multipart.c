#include "reader_multipart.h"
#include "block.h"
#include "local.h"
#include "reader.h"

#define UPLOAD_LIMIT (128UL * 1024)
#define FILE_LIMIT 2
#define BOUNDARY_ATTEMPTS 6

struct multipart {
	const Char *boundary;
	const Char *error;
	Char *data;
	UInt32 used;
	UInt32 capacity;
	UInt32 files[FILE_LIMIT];
	UInt16 file_count;
	Boolean collision;
};

static Boolean append(struct multipart *form, const void *bytes, UInt32 length)
{
	if (length > form->capacity - form->used) {
		form->error = "This form exceeds 128 KiB.";
		return false;
	}
	if (form->data && length)
		MemMove(form->data + form->used, bytes, length);
	form->used += length;
	return true;
}

static Boolean text(struct multipart *form, const Char *value)
{
	return append(form, value, StrLen(value));
}

static Boolean quoted(struct multipart *form, const Char *value, Boolean filename)
{
	while (*value) {
		UInt8 byte = *value++;
		Char utf8[3];
		UInt16 length;

		switch (byte) {
		case '"':
			if (!text(form, "%22"))
				return false;
			break;
		case '\r':
			if (!text(form, "%0D"))
				return false;
			break;
		case '\n':
			if (!text(form, "%0A"))
				return false;
			break;
		case '\\':
			if (!text(form, "%5C"))
				return false;
			break;
		default:
			if (filename)
				length = palm_form_glyph_utf8(byte, utf8);
			else {
				utf8[0] = byte;
				length = 1;
			}
			if (!append(form, utf8, length))
				return false;
			break;
		}
	}
	return true;
}

static Boolean has_boundary(struct multipart *form, const Char *value, UInt32 length)
{
	UInt16 size = StrLen(form->boundary);

	while (length >= size) {
		if (*value == *form->boundary && !MemCmp(value, form->boundary, size)) {
			form->collision = true;
			return true;
		}
		++value;
		--length;
	}
	return false;
}

static Boolean field_text(struct multipart *form, const Char *value)
{
	const Char *start = value;
	UInt32 position = form->used;

	while (*value) {
		if (*value != '\r' && *value != '\n') {
			++value;
			continue;
		}
		if (!append(form, start, value - start) || !text(form, "\r\n"))
			return false;
		if (*value++ == '\r' && *value == '\n')
			++value;
		start = value;
	}
	if (!append(form, start, value - start))
		return false;
	return !form->data || !has_boundary(form, form->data + position, form->used - position);
}

static const Char *basename(const Char *path)
{
	const Char *name = path;

	while (*path) {
		if (*path == '/' || *path == '\\')
			name = path + 1;
		++path;
	}
	return name;
}

static Boolean field_file(struct multipart *form, const Char *path)
{
	UInt32 length;
	UInt16 file;

	if (!text(form, "; filename=\"") || !quoted(form, basename(path), true) ||
	    !text(form, "\"\r\nContent-Type: application/octet-stream\r\n\r\n"))
		return false;
	if (!*path)
		return true;
	if (form->file_count >= FILE_LIMIT) {
		form->error = "Choose at most two files.";
		return false;
	}
	file = form->file_count++;
	if (!form->data) {
		if (!palm_local_read_upload(path, NULL, form->capacity - form->used, &length, &form->error))
			return false;
		form->files[file] = length;
	} else {
		if (form->files[file] > form->capacity - form->used) {
			form->error = "The selected file changed.";
			return false;
		}
		if (!palm_local_read_upload(path, form->data + form->used,
					    form->files[file], &length, &form->error))
			return false;
		if (length != form->files[file]) {
			form->error = "The selected file changed.";
			return false;
		}
		if (has_boundary(form, form->data + form->used, length))
			return false;
	}
	form->used += length;
	return true;
}

static Boolean encode(struct multipart *form, const struct palm_page *page, int control)
{
	unsigned int cursor = 0;
	const Char *name, *value;
	int file;

	form->used = 0;
	form->file_count = 0;
	form->collision = false;
	while (palm_page_form_field(page, control, &cursor, &name, &value, &file)) {
		UInt32 position;

		if (!text(form, "--") || !text(form, form->boundary) ||
		    !text(form, "\r\nContent-Disposition: form-data; name=\""))
			return false;
		position = form->used;
		if (!quoted(form, name, false) || !text(form, "\""))
			return false;
		if (form->data && has_boundary(form, form->data + position, form->used - position))
			return false;
		if (file) {
			if (!field_file(form, value))
				return false;
		} else if (!text(form, "\r\n\r\n") || !field_text(form, value)) {
			return false;
		}
		if (!text(form, "\r\n"))
			return false;
	}
	return text(form, "--") && text(form, form->boundary) && text(form, "--\r\n");
}

static void hex_word(Char *out, UInt32 value)
{
	static const Char hex[] = "0123456789abcdef";
	Int16 i;

	for (i = 7; i >= 0; --i) {
		out[i] = hex[value & 15];
		value >>= 4;
	}
}

Boolean palm_form_multipart(const struct palm_page *page, int control, Char **body,
			    UInt32 *length, Char content_type[PALM_MULTIPART_TYPE_SIZE],
			    const Char **error)
{
	static UInt32 submission;
	struct multipart form;
	Char boundary[] = "pElinks-000000000000000000000000";
	UInt16 attempt;

	*body = NULL;
	*length = 0;
	if (!palm_page_form_valid(page, control)) {
		*error = "Fill in the required fields.";
		return false;
	}
	MemSet(&form, sizeof(form), 0);
	hex_word(boundary + 8, TimGetSeconds());
	hex_word(boundary + 16, TimGetTicks());
	hex_word(boundary + 24, ++submission);
	form.boundary = boundary;
	form.capacity = UPLOAD_LIMIT;
	if (!encode(&form, page, control)) {
		*error = form.error;
		return false;
	}
	form.capacity = form.used;
	form.data = block_new(form.capacity);
	if (!form.data) {
		*error = "Not enough memory to send this form.";
		return false;
	}
	for (attempt = 0; attempt < BOUNDARY_ATTEMPTS; ++attempt) {
		if (encode(&form, page, control)) {
			*body = form.data;
			*length = form.used;
			StrCopy(content_type, "multipart/form-data; boundary=");
			StrCat(content_type, boundary);
			return true;
		}
		if (!form.collision)
			break;
		hex_word(boundary + 24, ++submission);
	}
	MemSet(form.data, form.capacity, 0);
	MemPtrFree(form.data);
	*error = form.error;
	if (form.collision)
		*error = "Could not prepare a multipart boundary.";
	return false;
}
