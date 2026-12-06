/* Presentation layer: turns an InspectionReport into plain, human or tree output. */
#ifndef FS_OUTPUT_H
#define FS_OUTPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "cli.h"
#include "inspect.h"

/* Writes the report to stream according to options. */
void output_render(FILE *stream, const InspectionReport *report, const CliOptions *options);

/* Formats a byte count. Raw form: "1536 bytes". Human form: "1.5 KB". */
void output_format_bytes(unsigned long long bytes, bool human, char *buf, size_t size);

#endif /* FS_OUTPUT_H */
