#ifndef INSTALLATION_ID_H
#define INSTALLATION_ID_H
/* Keep this ID unchanged during ordinary rebuilds and resets.
 * Generate a NEW UUID before reusing a device after erasing its counter pages.
 * Not a secret. It separates this installation from earlier cloud records. */
#define DS_INSTALLATION_WORDS { 0x172e79d4UL, 0xa92748eaUL, 0x84e677aeUL, 0x154ff744UL }
#endif
