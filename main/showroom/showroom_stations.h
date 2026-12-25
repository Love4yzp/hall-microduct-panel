#ifndef SHOWROOM_STATIONS_H
#define SHOWROOM_STATIONS_H

/*
 * Single place for the sticker numbers of the ducks on site. The runner reports
 * serial numbers only, so update these when a duck is swapped.
 *
 *   light  zone: duck #27, watched by Cam A, lamp driven by the runner
 *   motion zone: duck #24, watched by Cam B, driven by the visitor's gamepad
 */
#define SHOWROOM_LIGHT_DUCK  "#27"
#define SHOWROOM_MOTION_DUCK "#24"

/*
 * Gamepad buttons for the motion zone. The single source is
 * docs/showroom-pad-keys.json: copy a key here only after its status there is
 * "confirmed". While empty, the panel guide describes the action without
 * naming a button; fill one in and the guide writes it automatically.
 */
#define SHOWROOM_KEY_STAND "A"
#define SHOWROOM_KEY_SIT   "A"

#endif /* SHOWROOM_STATIONS_H */
