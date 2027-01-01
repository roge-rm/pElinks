#ifndef TEST_FILE_STREAM_H
#define TEST_FILE_STREAM_H

#include "PalmOS.h"

typedef FILE *FileHand;
#define fileModeReadWrite 1
#define fileModeTemporary 2
#define fileModeDontOverwrite 4
#define fileOriginBeginning SEEK_SET
#define FileOpen(card, name, type, creator, mode, err) tmpfile()
#define FileWrite(file, data, size, count, err) (*(err) = 0, fwrite(data, size, count, file))
#define FileRead(file, data, size, count, err) (*(err) = 0, fread(data, size, count, file))
#define FileSeek fseek
#define FileClose fclose

#endif
