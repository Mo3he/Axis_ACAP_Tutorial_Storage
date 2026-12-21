PROG = sto_files
SRCS = main.c
PKGS = axparameter axstorage glib-2.0

# No -Werror here, so it builds while TODOs are still open.
CFLAGS += -Wall -Wextra $(shell pkg-config --cflags $(PKGS))
LDLIBS += $(shell pkg-config --libs $(PKGS))

all: $(PROG)

$(PROG): $(SRCS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

clean:
	rm -f $(PROG) *.eap *LICENSE.txt
