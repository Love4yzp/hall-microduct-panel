/* Bad sample: hardcoded CJK user-visible text outside main/i18n/i18n_strings.def. */
#include "lvgl.h"

void page_bad_i18n(lv_obj_t *label)
{
    lv_label_set_text(label, "未国际化文案");
}
