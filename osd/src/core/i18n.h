#ifndef AUGMA_CORE_I18N_H
#define AUGMA_CORE_I18N_H

#include <libintl.h>
#define _(message) dgettext("augma", message)
#define N_(message) (message)
#define NI_(message) message

#endif
