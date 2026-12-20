#
#	A three-file program with a real recipe, built by make on the i386.
#
#	This is the smallest thing that answers "can the machine BUILD" as
#	opposed to "can the machine compile".  cc alone proves the compiler;
#	this proves make opens the Makefile, sees foo.o and bar.o are missing,
#	runs the recipes in order, and links -- on the target machine, with
#	nothing cross-built in the loop.
#
#	A TAB, not spaces, and it survived the trip because this file was
#	built on the host and carried on the medium; a Makefile typed at the
#	console cannot hold one.
#
OBJS=	foo.o bar.o main.o

prog:	${OBJS}
	cc -o prog ${OBJS}

foo.o:	foo.c
	cc -c foo.c

bar.o:	bar.c
	cc -c bar.c

main.o:	main.c
	cc -c main.c

clean:
	rm -f prog ${OBJS}

all:	prog
