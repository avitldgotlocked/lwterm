-- lwterm configuration (Lua 5.4/5.5)
--
-- Copy to ~/.config/lwterm/lwterm.lua. Every key is optional: anything you
-- leave out keeps its default. The file is plain Lua, so you can compute
-- values, use os.getenv(), split themes into modules (require "themes.x"
-- searches the config directory), and bind keys to Lua functions.
--
-- Changes are applied live when the file is saved (live_reload = true).

local config = {}

config.font = {
  family = "monospace",        -- any fontconfig family name
  size = 11.0,                 -- points
  -- bold = { family = "JetBrains Mono", style = "ExtraBold" },
  -- italic = { style = "Italic" },
  -- bold_italic = { },
  offset = { x = 0, y = 0 },   -- extra space added to each cell (px)
  glyph_offset = { x = 0, y = 0 },
  hinting = "light",           -- "none" | "light" | "full"
  builtin_box_drawing = true,  -- draw box/block/powerline glyphs pixel-perfect
  ligatures = false,           -- programming ligatures (-> => != ...) via HarfBuzz
  bold_is_bright = false,      -- bold text uses the bright palette colours
}

config.window = {
  padding = { x = 4, y = 4 },
  dimensions = { columns = 100, lines = 30 },
  opacity = 1.0,               -- < 1.0 needs a compositor
  decorations = true,
  title = "lwterm",
  dynamic_title = true,        -- let programs set the title (OSC 0/2)
  class = "lwterm",
  startup_mode = "windowed",   -- "windowed" | "maximized" | "fullscreen"
  -- dpi_scale = 1.0,          -- multiply the detected scale (e.g. 2.0 on X11 HiDPI)
}

config.scrollback = {
  lines = 10000,
  multiplier = 3,              -- lines per wheel notch
}

config.colors = {
  foreground = "#c5c8c6",
  background = "#1d1f21",
  normal = { "#1d1f21", "#cc6666", "#b5bd68", "#f0c674", "#81a2be", "#b294bb", "#8abeb7", "#c5c8c6" },
  bright = { "#666666", "#d54e53", "#b9ca4a", "#e7c547", "#7aa6da", "#c397d8", "#70c0b1", "#eaeaea" },
  -- indexed = { [16] = "#ff8800" },
  cursor = { cursor = "none", text = "none" },        -- "none" = use the cell's colours
  selection = { background = "none", foreground = "none" }, -- "none" = inverse video
  search = { background = "#b5bd68", foreground = "#1d1f21", focused = "#f0c674" },
  bar = { background = "#c5c8c6", foreground = "#1d1f21" },
  dim_percent = 66,
}

config.cursor = {
  style = "block",             -- "block" | "underline" | "beam"
  blink = false,
  blink_interval = 600,        -- ms
  blink_timeout = 5,           -- stop blinking after N idle seconds (0 = never)
  unfocused_hollow = true,
  -- thickness = 2,            -- beam/underline thickness in px
}

config.shell = {
  program = os.getenv("SHELL") or "/bin/sh",
  args = { "-l" },
}
-- config.working_directory = os.getenv("HOME")

config.env = {
  COLORTERM = "truecolor",
  -- TERM = "lwterm",          -- after: tic -x extra/lwterm.terminfo
}

config.mouse = {
  hide_when_typing = false,
  url_launcher = "xdg-open",   -- Ctrl+click opens URLs and OSC 8 hyperlinks
}

config.selection = {
  save_to_clipboard = false,   -- also copy selections to the clipboard (always to PRIMARY)
  semantic_escape_chars = ",│`|:\"' ()[]{}<>\t",
}

config.bell = {
  visual = true,
  duration = 120,
  color = "#ffffff",
  urgent = true,               -- set the urgency hint when unfocused
  -- command = "paplay /usr/share/sounds/freedesktop/stereo/bell.oga",
}

config.osc52 = "copy"           -- "disabled" | "copy" | "copy_paste"
config.live_reload = true

-- Key bindings are added on top of the defaults; a binding with the same key
-- and mods replaces the default. action = "None" unbinds (passes the key on).
--
-- Actions: Copy Paste PasteSelection IncreaseFontSize DecreaseFontSize
-- ResetFontSize ScrollPageUp ScrollPageDown ScrollHalfPageUp ScrollHalfPageDown
-- ScrollLineUp ScrollLineDown ScrollToTop ScrollToBottom ScrollToPreviousPrompt
-- ScrollToNextPrompt ClearHistory ResetTerminal SpawnNewInstance
-- ToggleFullscreen SearchForward SearchBackward ReloadConfig Quit
-- ClearSelection Ignore
--
-- `fn` receives the lwterm API table: send(str), action(name), copy(),
-- paste(), selection(), set_font_size(pt), get_font_size(), spawn(cmd),
-- spawn_new_instance(), set_title(str).
config.keys = {
  -- { key = "C", mods = "Ctrl|Shift", action = "Copy" },
  -- { key = "Return", mods = "Ctrl|Shift", fn = function(t) t:spawn_new_instance() end },
  -- { key = "L", mods = "Alt", chars = "ls -la\r" },
  -- { key = "U", mods = "Ctrl|Shift", fn = function(t)
  --     local s = t:selection()
  --     if s then t:spawn("xdg-open 'https://duckduckgo.com/?q=" .. s .. "'") end
  --   end },
}

return config
