#ifndef object_h
#define object_h
#ifndef lint
#endif not lint

struct {
    unsigned int stringsize;	/* size of the dumped string table */
    unsigned int nsyms;		/* number of symbols */
    unsigned int nfiles;	/* number of files */
    unsigned int nlines;	/* number of lines */
} nlhdr;

#include "languages.h"
#include "symbols.h"

#ifndef N_MOD2
#endif
String objname ;
integer objsize;
Language curlang;
Symbol curmodule;
Symbol curparam;
Symbol curcomm;
Symbol commchain;
String curfilename (/*  */);
Symbol curblock;
pushBlock (/* b */);
changeBlock (/* b */);
enterblock (/* b */);
exitblock (/*  */);
readobj (/* file */);
String getcont (/*  */);
objfree (/*  */);
chkUnnamedBlock (/*  */);
#endif
