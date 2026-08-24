OBS_SRC ?= /home/ubuntu/obsdev/obs-studio-30.2.3/libobs
OBS_INC ?= /home/ubuntu/obsdev/include
OBS_LIB ?= /home/ubuntu/obsdev

CFLAGS = -O2 -Wall -I$(OBS_SRC) -I$(OBS_INC)

windows: cam-frame.dll
linux: cam-frame.so

cam-frame.dll: src/cam-frame.c
	x86_64-w64-mingw32-gcc $(CFLAGS) -shared -static-libgcc -o $@ $< -L$(OBS_LIB) -lobs

cam-frame.so: src/cam-frame.c
	gcc $(CFLAGS) -fPIC -shared -o $@ $< -lobs

package: cam-frame.dll
	rm -rf dist && mkdir -p dist/obs-plugins/64bit dist/data/obs-plugins/cam-frame
	cp cam-frame.dll dist/obs-plugins/64bit/
	cp -r data/* dist/data/obs-plugins/cam-frame/
	cd dist && zip -r ../cam-frame-windows-x64.zip obs-plugins data

clean:
	rm -rf cam-frame.dll cam-frame.so dist cam-frame-windows-x64.zip
