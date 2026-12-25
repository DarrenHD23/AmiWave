/*
 * AmiWave - the version, for every program and module in the archive.
 * AW_DATE comes from the Makefile (the build's date, dd.mm.yyyy).
 */
#ifndef AW_AWVERSION_H
#define AW_AWVERSION_H

#define AW_VERSION   "1.01"
#ifndef AW_DATE
#define AW_DATE      "25.12.2026"
#endif
#ifndef AW_BUILD
#define AW_BUILD     ""
#endif

/* the "$VER:" string the Version command and Workbench's Information read */
#define AW_VERSTAG(name) "$VER: " name " " AW_VERSION " (" AW_DATE ")"

#endif
