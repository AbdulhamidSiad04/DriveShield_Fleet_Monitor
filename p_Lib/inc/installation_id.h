#ifndef INSTALLATION_ID_H
#define INSTALLATION_ID_H
/* Keep this ID unchanged during ordinary rebuilds and resets.
 * Generate a NEW UUID before reusing a device after erasing its counter pages.
 * Not a secret. It separates this installation from earlier cloud records. */
// hamid's bench board (new id 2026-11-28 so it never collides with phalpreet's records)
// old shared id: { 0x172e79d4UL, 0xa92748eaUL, 0x84e677aeUL, 0x154ff744UL }
#define DS_INSTALLATION_WORDS { 0x6a6d56bfUL, 0x3a57400cUL, 0x9d004bfdUL, 0xfa296ae8UL }
#endif