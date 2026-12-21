PROG = sto_files
SRCS = main.c
PKGS = axparameter axstorage glib-2.0

CFLAGS += -Wall -Wextra -Werror $(shell pkg-config --cflags $(PKGS))
LDLIBS += $(shell pkg-config --libs $(PKGS))

all: $(PROG)

$(PROG): $(SRCS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

clean:
	rm -f $(PROG) *.eap *LICENSE.txt
