# WinUI reference

The shared SF title bar in [SF Desktop](https://github.com/assnssters/sf-desktop/blob/main/native/frame.c) adapts the layout and
visual states in Microsoft's [TitleBar.xaml](https://github.com/microsoft/microsoft-ui-xaml/blob/fd1299e0675794cb63ad33842895b39ff009570c/controls/dev/TitleBar/TitleBar.xaml).
The icon, title, optional subtitle, compact mode and inactive colors are
implemented in C and rendered by `sfscreen` for all three backends.
The SF renderer, icons, sizing, mouse handling and keyboard bindings are local.
There is no dependency on the XAML runtime. The upstream MIT license is in
[LICENSE](LICENSE).
