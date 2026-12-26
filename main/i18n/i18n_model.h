#ifndef I18N_MODEL_H
#define I18N_MODEL_H

#include "i18n.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize language model: restores saved NVS language (default ZH),
 * subscribes to VIEW_EVENT_LANG_SET, and publishes VIEW_EVENT_LANG_CHANGED. */
void i18n_model_init(void);

/* True while the showroom runner is RUNNING or ABORTING. */
bool i18n_model_is_switch_blocked(void);

/* Simulator helper: override initial language before views start. */
void i18n_model_set_initial(enum app_lang lang);

#ifdef __cplusplus
}
#endif

#endif /* I18N_MODEL_H */
