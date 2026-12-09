Name:           klak
Version:        0.4.0
Release:        1%{?dist}
Summary:        Typewriter sounds and layout switching for Linux
License:        CC0-1.0
Source0:        %{name}-%{version}.tar.gz
BuildRequires:  gcc
BuildRequires:  make
BuildRequires:  pkgconf-pkg-config
BuildRequires:  gtk4-devel >= 4.10
BuildRequires:  pulseaudio-libs-devel
Requires:       gtk4 >= 4.10
Requires:       pulseaudio-libs
Requires:       ibus
Requires:       python3-gobject
Requires:       hunspell
Requires:       hunspell-en-US
Requires:       hunspell-ru

%description
Klak plays typewriter and keyboard sounds for global key presses on Linux.
It provides several CC0 sound themes, a GTK4 control window, an IBus
English/Russian layout switcher and a StatusNotifierItem tray icon.

%prep
%autosetup -n klak-c

%build
%make_build

%install
install -Dpm0755 klak %{buildroot}%{_bindir}/klak
install -Dpm0644 klak.desktop %{buildroot}%{_datadir}/applications/klak.desktop
install -Dpm0644 packaging/icons/ru.serotoninja.Klak.svg %{buildroot}%{_datadir}/icons/hicolor/scalable/apps/ru.serotoninja.Klak.svg
install -Dpm0755 ibus/klak_switcher.py %{buildroot}%{_libexecdir}/ibus-engine-klak
install -Dpm0644 packaging/ibus/klak-switcher.xml %{buildroot}%{_datadir}/ibus/component/klak-switcher.xml
install -Dpm0644 LICENSE %{buildroot}%{_licensedir}/%{name}/LICENSE
install -Dpm0644 packaging/licenses/hunspell-ru-LICENSE %{buildroot}%{_licensedir}/%{name}/hunspell-ru-LICENSE
install -Dpm0644 README.md %{buildroot}%{_docdir}/%{name}/README.md
install -Dpm0644 SOURCES.md %{buildroot}%{_docdir}/%{name}/SOURCES.md
install -d %{buildroot}%{_datadir}/klak/themes
cp -a themes/. %{buildroot}%{_datadir}/klak/themes/

%files
%{_bindir}/klak
%{_datadir}/applications/klak.desktop
%{_datadir}/icons/hicolor/scalable/apps/ru.serotoninja.Klak.svg
%{_libexecdir}/ibus-engine-klak
%{_datadir}/ibus/component/klak-switcher.xml
%{_datadir}/klak/themes/
%license %{_licensedir}/%{name}/LICENSE
%license %{_licensedir}/%{name}/hunspell-ru-LICENSE
%doc %{_docdir}/%{name}/README.md
%doc %{_docdir}/%{name}/SOURCES.md
