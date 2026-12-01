#pragma once
#include <3ds.h>
#include <stdio.h>
typedef bool (*FouruProgress)(unsigned phase, size_t acknowledged, size_t size);
int fouru_send(const char *path, bool bulk, FILE *log, FouruProgress callback);
const char *fouru_stage(void);
