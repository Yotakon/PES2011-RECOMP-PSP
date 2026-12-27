/* P11VK — carga de modelos .p11m para el motor gráfico propio. */
#ifndef PES11_RENDER_ASSET_H
#define PES11_RENDER_ASSET_H

#include <stddef.h>
#include "model.h"

/* Lee un .p11m (bloques GEOM/MATL/TEX) y llena un p11m_model en memoria.
 * Devuelve 0 o -1 con el motivo en err. */
int render_asset_load_p11m(const char *path, long entry_id, p11m_model *m,
                           char *err, size_t errlen);

#endif
