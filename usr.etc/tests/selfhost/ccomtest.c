/*
 * ccomtest.c -- can the port's own compiler compile a program?
 *
 * Writes a C source, execs /bin/ccom on it, and checks that assembly came
 * out.  This is the second self-hosting step: the assembler was the first
 * (see selfhost.c), and the compiler is the one that needs memory.
 *
 * ccom's image is 169KB text + 33KB data + 276KB bss = 478KB, and the fixed
 * user window is 1MB -- so it fits, with about 570KB to spare for its own
 * heap.  If it does not, this test is where that shows.
 */

#include <signal.h>
/*
 * The source ccom will compile.  ONE literal -- adjacent string
 * concatenation is not supported by this compiler.
 */
char	csrc[] = "int main(){return 42;}\n";
puts5(s) char *s; { register char *p; register int n;
	for (p=s,n=0;*p++;n++); write(2,s,n); }
main(){
	register int pid,w,fd,i;
	puts5("CCOM-TEST-START\n");
	while (wait((int *)0) > 0);
	fd=creat("/t.c",0644);
	if(fd<0){puts5("CCOM-FAIL creat\n");return 1;}
	for(i=0;csrc[i];i++);
	if(write(fd,csrc,i)!=i){puts5("CCOM-FAIL write\n");return 1;}
	close(fd);
	puts5("CCOM-WROTE source\n");
	pid=fork();
	if(pid==0){
		execl("/bin/ccom","ccom","/t.c","/t.s",(char*)0);
		puts5("CCOM-EXEC-FAILED\n"); exit(1);
	}
	while((w=wait((int*)0))!=pid) if(w==-1) break;
	puts5("CCOM-RAN\n");
	if((fd=open("/t.s",0))<0){puts5("CCOM-FAIL no .s\n");return 1;}
	close(fd);
	puts5("CCOM-OUT wrote assembly\n");
	puts5("CCOM-OK\n");
	for(;;) pause();
}
