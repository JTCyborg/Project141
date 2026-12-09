.PHONY: all clean

all:
	bash build/build.sh

clean:
	rm -rf build/out
