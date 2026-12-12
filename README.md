<p align="center">
  <img src="docs/logo.png" alt="lwterm logo" width="128">
</p>

<h1 align="center">lwterm</h1>

A small, fast terminal emulator for Linux. It renders on the GPU, starts instantly, and stays out of your way. Configuration is a single Lua file.

## Features

- **Fast.** GPU rendering keeps scrolling smooth under heavy output, and the terminal uses no CPU while idle.
- **Images in the terminal.** Supports Sixel and the kitty graphics protocol, so tools like `chafa`, `timg` and `kitten icat` work.
- **Configured in Lua.** Bind keys to your own functions and see changes the moment you save.

## Installation

You'll need a C compiler, `make`, `pkg-config`, and the development packages for SDL2, FreeType, Fontconfig, HarfBuzz, Lua (5.4 or newer), libpng and zlib.

On Fedora:

```sh
sudo dnf install gcc make pkgconf SDL2-devel freetype-devel fontconfig-devel harfbuzz-devel lua-devel libpng-devel zlib-devel
```

On Debian or Ubuntu:

```sh
sudo apt install build-essential pkg-config libsdl2-dev libfreetype-dev libfontconfig-dev libharfbuzz-dev liblua5.4-dev libpng-dev zlib1g-dev
```

Then build and install:

```sh
make
sudo make install
```

This installs to `/usr/local`; use `sudo make install PREFIX=/usr` to install elsewhere. `sudo make uninstall` removes it.

## Configuration

lwterm works without a config file. To customise it, copy the example:

```sh
mkdir -p ~/.config/lwterm
cp examples/lwterm.lua ~/.config/lwterm/lwterm.lua
```

The example sets a colour theme, a font and a few handy keybindings. Every option is listed with its default in [`docs/lwterm.lua`](docs/lwterm.lua).

Some useful default keys:

| Keys | Action |
|---|---|
| Ctrl+Shift+C / V | Copy / paste |
| Ctrl+= / Ctrl+- | Bigger / smaller text |
| Shift+PageUp / PageDown | Scroll through history |
| Ctrl+Shift+F | Search |
| Ctrl+click | Open a link |
