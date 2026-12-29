# ShineOS

[Español](#español)

A desktop system based on Ubuntu 26.04.1, with KDE Plasma or GNOME: you choose when you install it.

## Get it on a USB drive

You need a 16 GB USB drive (8 GB is too tight on some models) and a 64-bit Intel or AMD computer with UEFI or BIOS.

1. From [Releases](../../releases/latest), download the four parts (`.001` to `.004`) and the `.sha256` file into one empty folder.
2. Download **Shine Unite and Flash** for macOS or Windows from the same place.
3. Open it, choose the folder, choose the USB drive and press **Unite and flash**. It erases the drive.

The program checks the four parts before it touches the drive, joins them while writing, and reads the drive back at the end. It only lists USB sticks and memory cards, never hard drives or SSDs.

The programs are not signed with a paid certificate yet, so the system warns you the first time:
- **macOS**: open it, close the warning, then go to System Settings > Privacy & Security > **Open Anyway**.
- **Windows**: in the blue window, **More info** > **Run anyway**.

### Without the program

```sh
cat ShineOS-1.0-amd64.iso.00? > ShineOS-1.0-amd64.iso      # macOS and Linux
shasum -a 256 ShineOS-1.0-amd64.iso                        # compare with the first line of the .sha256
```
```bat
copy /b ShineOS-1.0-amd64.iso.001+ShineOS-1.0-amd64.iso.002+ShineOS-1.0-amd64.iso.003+ShineOS-1.0-amd64.iso.004 ShineOS-1.0-amd64.iso
```

## Build Shine Unite and Flash

Everything builds on a Mac. `engine/` is the same code for both systems.

```sh
zsh mac/build.zsh        # needs Xcode
zsh windows/build.zsh    # needs MinGW-w64
zsh tests/run.zsh
```

ShineOS is made by Coki Studios. It is not made, approved or supported by Canonical. Ubuntu is a trademark of Canonical Ltd. Each package keeps its own license, in `/usr/share/doc`; the sources of the Ubuntu packages are at [archive.ubuntu.com](https://archive.ubuntu.com/ubuntu/).

---

# Español

Un sistema de escritorio basado en Ubuntu 26.04.1, con KDE Plasma o GNOME: eliges al instalarlo.

## Ponerlo en una USB

Necesitas una USB de 16 GB (una de 8 GB queda muy justa en algunos modelos) y una computadora Intel o AMD de 64 bits.

1. En [Releases](../../releases/latest), descarga las cuatro partes (`.001` a `.004`) y el archivo `.sha256` en una carpeta vacía.
2. Descarga ahí mismo **Shine Unite and Flash** para macOS o Windows.
3. Ábrelo, elige la carpeta, elige la USB y pulsa **Unir y grabar**. La USB se borra.

El programa comprueba las cuatro partes antes de tocar la USB, las une mientras graba y al final lee la USB para confirmar. Solo muestra memorias USB y tarjetas, nunca discos duros ni SSD.

Los programas aún no están firmados con un certificado de pago, así que el sistema avisa la primera vez:
- **macOS**: ábrelo, cierra el aviso y ve a Configuración del Sistema > Privacidad y seguridad > **Abrir de todos modos**.
- **Windows**: en la ventana azul, **Más información** > **Ejecutar de todas formas**.

ShineOS es de Coki Studios. Canonical no lo hace, no lo aprueba ni le da soporte. Ubuntu es una marca de Canonical Ltd. Cada paquete conserva su licencia, en `/usr/share/doc`.
