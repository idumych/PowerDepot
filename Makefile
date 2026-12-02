# Power Depot: finds, installs and updates apps from the system's repositories,
# HaikuDepotServer and forge releases. Haiku/Renku only.
#   make        -> ./PowerDepot (on Haiku or Renku; HAIKU_CROSS=1 cross-builds arm64)
#   make test   -> host-side unit tests (any OS)

NAME     := PowerDepot
RDEF     := PowerDepot.rdef
CXX      ?= g++
CXXFLAGS ?= -O2 -g
# BColumnListView: in the private headers on R1/beta6, a static library
PRIVATE  := /boot/system/develop/headers/private
override CXXFLAGS += -std=c++17 -Wall -Wno-multichar -Isrc/core -Isrc/app
CORE     := src/core/Archive.cpp src/core/Catalog.cpp src/core/Defaults.cpp src/core/Hds.cpp \
            src/core/Json.cpp src/core/Run.cpp src/core/Search.cpp \
            src/core/Source.cpp \
            src/core/Spritz.cpp src/core/SpritzLatest.cpp
CORE     += src/core/ForgeMedia.cpp
SRCS     := $(CORE) src/app/App.cpp src/app/Common.cpp src/app/DetailView.cpp \
            src/app/ForgeWindows.cpp src/app/MainWindow.cpp src/app/Packages.cpp src/app/PlanWindow.cpp \
            src/app/Work.cpp \
            src/app/SpritzSync.cpp src/app/SpritzLatestWork.cpp
SRCS     += src/app/ForgeMediaWork.cpp
LIBS     := -lbe -lpackage -lcolumnlistview -ltranslation -lz

ifneq ($(HAIKU_CROSS),)
  # . <work>/env.sh from tools/haiku-arm64/make-sysroot.sh first
  override CXXFLAGS += $(HAIKU_CROSS_CFLAGS)
  PRIVATE := $(HAIKU_ARM64_SYSROOT)/develop/headers/private
  override LDFLAGS  += $(HAIKU_CROSS_LDFLAGS)
endif
override CXXFLAGS += -I$(PRIVATE)/interface
INSTALL_DIR := $(shell finddir B_USER_NONPACKAGED_DIRECTORY 2>/dev/null)/apps

OBJS := $(patsubst %.cpp,obj/%.o,$(SRCS))

all: $(NAME)

obj/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

-include $(OBJS:.o=.d)

$(NAME): $(OBJS) $(RDEF)
	$(CXX) $(LDFLAGS) $(OBJS) -o $@ $(LIBS)
	rc -o obj/$(NAME).rsrc $(RDEF)
	xres -o $@ obj/$(NAME).rsrc
	@if command -v mimeset >/dev/null 2>&1; then mimeset -f $@; fi

test:
	@mkdir -p obj
	$(CXX) -std=c++17 -Wall -pthread -Isrc/core $(CORE) tests/test_core.cpp -o obj/test_core -lz
	./obj/test_core
	$(CXX) -std=c++17 -Wall -Isrc/core src/core/ForgeMedia.cpp src/core/Source.cpp src/core/Json.cpp tests/test_forge_media.cpp -o obj/test_forge_media
	./obj/test_forge_media

hpkg:
	sh packaging/build-hpkg.sh

install: all
	mkdir -p "$(INSTALL_DIR)"
	cp $(NAME) "$(INSTALL_DIR)/"

clean:
	rm -rf obj $(NAME)

.PHONY: all test hpkg install clean
