.PHONY: test test-protocol mutation inspect build dist

VERSION ?= $(shell tr -d '[:space:]' < version.txt)
DIST := dist/TheysGone-$(VERSION)

test: test-protocol
	poetry run python -m unittest discover -s tools -p 'test_*.py' -v

test-protocol:
	@bin=$$(mktemp /tmp/theys-gone-protocol.XXXXXX); \
	trap 'rm -f "$$bin"' EXIT; \
	$(CXX) -std=c++20 -Wall -Wextra -Werror tools/test_protocol.cpp -o "$$bin" && "$$bin"

# Each rule twin disables one save, story or mission rule; the tests must fail for every twin.
mutation:
	CXX="$(CXX)" bash tools/mutation_twins.sh

inspect:
	@poetry run python tools/engine_discovery.py --exe "$(EXE)" --manifest "$(MANIFEST)" --inventory config/steam-19221447.json

build:
	bash build.sh

# Release archive: the plugin, branding pak, licenses and the README. Settings have built-in defaults.
dist: build
	rm -rf "$(DIST)" "$(DIST).zip"
	mkdir -p "$(DIST)"
	cp package/TheysGone.asi LICENSE README.md "$(DIST)/"
	mkdir -p "$(DIST)/BendGame/Content/Paks"
	cp package/BendGame/Content/Paks/pakchunk99-TheysGone_Brand_P.pak "$(DIST)/BendGame/Content/Paks/"
	cd dist && zip -qr -X "TheysGone-$(VERSION).zip" "TheysGone-$(VERSION)"
	cd dist && shasum -a 256 "TheysGone-$(VERSION).zip" > "TheysGone-$(VERSION).zip.sha256"
	@echo "packaged dist/TheysGone-$(VERSION).zip"
