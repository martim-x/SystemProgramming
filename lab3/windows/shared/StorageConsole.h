#pragma once

#include "HT.h"
#include <cstdio>

int ReportError(HT::HTHANDLE* storage = nullptr);
void PrintStorage(const char* action, const HT::HTHANDLE* storage);
