# Makefile
#
ifdef TCAMAKE_DEBUG
OPT_FLAGS= 	-g
endif

# custom lib/includes
INCLUDES=	-I../include
LFLAGS=		-L../lib
# libtcajson.a is linked as a prerequisite ($^) of each test binary
LIBS=
CXXFLAGS=	-std=c++11

BIN=		jsontest jsoncreate jsonregress
OBJS=		jsontest.o jsoncreate.o jsonregress.o
TCAJSON_LIB=	../lib/libtcajson.a

ALL_OBJS=	$(OBJS) 
ALL_BINS=	$(BIN)


ifeq ($(TCAMAKE_HOME),)
	export TCAMAKE_HOME := $(shell realpath ../tcamake)
endif

include $(TCAMAKE_HOME)/tcamake_include


all: jsontest jsoncreate jsonregress

# relink the tests whenever the library is rebuilt
jsontest: jsontest.o $(TCAJSON_LIB)
	$(make-cxxbin-rule)
	@echo

jsoncreate: jsoncreate.o $(TCAJSON_LIB)
	$(make-cxxbin-rule)
	@echo

jsonregress: jsonregress.o $(TCAJSON_LIB)
	$(make-cxxbin-rule)
	@echo

# build and run all tests, stopping at the first failure
.PHONY: test
test: all
	./jsontest
	@echo
	./jsoncreate
	@echo
	./jsonregress
	@echo

clean:
	$(RM) $(ALL_OBJS) \
	*.d *.D *.o src/*.d src/*.D src/*.bd src/*.o
	@echo

distclean: clean
	$(RM) $(ALL_BINS)
	@echo

install:
ifdef TCAMAKE_PREFIX
	@echo
endif
