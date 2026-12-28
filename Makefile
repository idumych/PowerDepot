# Power Depot: finds, installs and updates apps from the system's repositories,
# HaikuDepotServer and forge releases on Haiku/Renku, and from forge releases on V\OS.
#   make        -> ./PowerDepot (on Haiku or Renku; HAIKU_CROSS=1 cross-builds x86_64 or arm64;
#                  on V\OS, or with tools/vos-sdk's env.sh: pkg-config vos)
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
            src/core/Spritz.cpp src/core/SpritzLatest.cpp src/core/Text.cpp
CORE     += src/core/ForgeMedia.cpp
SRCS     := $(CORE) src/app/App.cpp src/app/Common.cpp src/app/DetailView.cpp \
            src/app/ForgeWindows.cpp src/app/LogWindow.cpp src/app/MainWindow.cpp src/app/Packages.cpp src/app/PlanWindow.cpp \
            src/app/Work.cpp \
            src/app/SpritzSync.cpp src/app/SpritzLatestWork.cpp
SRCS     += src/app/ForgeMediaWork.cpp
LIBS     := -lbe -lpackage -lcolumnlistview -ltranslation -lz

RESOURCES = rc -o obj/$(NAME).rsrc $(RDEF) && xres -o $@ obj/$(NAME).rsrc

ifneq ($(HAIKU_CROSS),)
  # . <work>/env.sh from tools/haiku-cross/make-sysroot.sh (x86_64 or arm64) first
  override CXXFLAGS += $(HAIKU_CROSS_CFLAGS)
  PRIVATE := $(HAIKU_CROSS_SYSROOT)/develop/headers/private
  override LDFLAGS  += $(HAIKU_CROSS_LDFLAGS)
else ifeq ($(shell uname -s),Haiku)
else ifeq ($(shell pkg-config --exists vos 2>/dev/null && echo yes),yes)
  # VitruvianOS: dpkg and apt in place of the package kit (PackagesVos.cpp)
  VOS_PRIVATE ?= /system/develop/headers/private
  PRIVATE  := $(VOS_PRIVATE)
  override CXXFLAGS += $(shell pkg-config --cflags vos) -fPIC -DAPP_VOS -I$(VOS_PRIVATE)/..
  SRCS     += src/app/PackagesVos.cpp
  LIBS     := $(shell pkg-config --libs vos) -lcolumnlistview -ltranslation -lz
  # V\OS keeps the signature both as resources and as attributes; the buildtools
  # need absolute paths
  RESOURCES = rc -o $(CURDIR)/obj/$(NAME).rsrc $(CURDIR)/$(RDEF) \
              && xres -o $(CURDIR)/$@ $(CURDIR)/obj/$(NAME).rsrc \
              && resattr -O -o $(CURDIR)/$@ $(CURDIR)/obj/$(NAME).rsrc
endif
override CXXFLAGS += -I$(PRIVATE)/interface
INSTALL_DIR := $(or $(shell finddir B_USER_NONPACKAGED_DIRECTORY 2>/dev/null),$(HOME)/config/non-packaged)/apps

OBJS := $(patsubst %.cpp,obj/%.o,$(SRCS))

all: $(NAME)

obj/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

-include $(OBJS:.o=.d)

$(NAME): $(OBJS) $(RDEF)
	$(CXX) $(LDFLAGS) $(OBJS) -o $@ $(LIBS)
	$(RESOURCES)
	@# cross builds: build-hpkg-cross.sh runs mimeset with the sysroot's MIME database
	@if [ -z "$(HAIKU_CROSS)" ] && command -v mimeset >/dev/null 2>&1; then mimeset -f $@; fi

test:
	@mkdir -p obj
	$(CXX) -std=c++17 -Wall -pthread -Isrc/core $(CORE) tests/test_core.cpp -o obj/test_core -lz
	./obj/test_core
	$(CXX) -std=c++17 -Wall -Isrc/core src/core/ForgeMedia.cpp src/core/Source.cpp src/core/Json.cpp src/core/Text.cpp tests/test_forge_media.cpp -o obj/test_forge_media
	./obj/test_forge_media

hpkg:
	sh packaging/build-hpkg.sh

install: all
	mkdir -p "$(INSTALL_DIR)"
	cp $(NAME) "$(INSTALL_DIR)/"

clean:
	rm -rf obj $(NAME)

.PHONY: all test hpkg install clean
