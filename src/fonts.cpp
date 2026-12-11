#include "fonts.h"

// Die eigenen Schriften enthalten Latin-1 + Latin Extended-A, Text wird unveraendert angezeigt.
String tr(const char *utf8) { return String(utf8); }
