import pathlib


def qemu_command(image):
    config = pathlib.Path(image).resolve().parent.parent / 'qemu-command.txt'
    if not config.is_file():
        return ['qemu-system-x86_64']
    command = config.read_text().splitlines()
    if not command or any(not argument for argument in command):
        raise RuntimeError(f'invalid QEMU command: {config}')
    return command


def device_args(image, config_name="qemu-device-args.txt", volume=None):
    build_dir = pathlib.Path(image).resolve().parent.parent
    config = build_dir / config_name
    if not config.is_file():
        raise RuntimeError(f"configure the image build first: missing {config}")
    args = config.read_text().splitlines()
    if volume is not None:
        args = with_volume(args, volume)
    return args


def with_volume(args, volume):
    """The same device arguments with the spare AHCI seat carrying `volume`."""
    args = list(args)
    for index, argument in enumerate(args):
        if argument.startswith("format=raw,file=") and argument.endswith(",if=none,id=spare"):
            args[index] = f"format=raw,file={volume},if=none,id=spare"
    return args
