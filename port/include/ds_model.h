#ifndef DS_MODEL_H
#define DS_MODEL_H
/* The console that takes the place of the N64 logo in the intro: a silver handheld with two screens, modelled after a photograph by Evan-Amos (CC0), without its lettering. It is built here from
 * coloured polygons. It is finer than the logo's model by this factor, which the object's scale makes up for. */
#define DS_MODEL_FINENESS 6.15f /* makes it as tall as the logo was */
struct ObjectModel;
int ds_model_size(void);
void ds_model_build(struct ObjectModel *model);
#endif
