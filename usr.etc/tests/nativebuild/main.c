extern int foo();
extern int bar();
extern int printf();

main()
{
	printf("NATIVE-BUILD %d\n", foo() + bar());
	return foo() + bar();
}
