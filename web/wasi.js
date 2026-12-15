// Runs universal_crc, compiled for WASI, in the browser or in Node.js.
//
// Only the system calls the tool uses are provided: its arguments, standard
// output and error, and files written to one directory, /out, kept in memory.
// Each run gets a fresh instance, so runs do not affect each other.

const OUT_DIR = '/out';
const OUT_DIR_FD = 3;

const ERRNO_SUCCESS = 0;
const ERRNO_BADF = 8;
const ERRNO_SPIPE = 70;

const FILETYPE_CHARACTER_DEVICE = 2;
const FILETYPE_DIRECTORY = 3;
const FILETYPE_REGULAR_FILE = 4;

class Exit {
    constructor(code) {
        this.code = code;
    }
}

// Returns { status, stdout, stderr, files }, where files maps the names of
// the files written to /out to their contents.
export async function runTool(module, args) {
    const encoder = new TextEncoder();
    const decoder = new TextDecoder();
    const argv = ['universal_crc', ...args].map((arg) => encoder.encode(arg + '\0'));
    const output = { 1: [], 2: [] };
    const files = new Map();
    const open = new Map();
    let nextFd = OUT_DIR_FD + 1;
    let memory;

    const view = () => new DataView(memory.buffer);
    const bytes = () => new Uint8Array(memory.buffer);

    const wasi = {
        args_sizes_get(argcPtr, sizePtr) {
            view().setUint32(argcPtr, argv.length, true);
            view().setUint32(sizePtr, argv.reduce((sum, arg) => sum + arg.length, 0), true);
            return ERRNO_SUCCESS;
        },

        args_get(argvPtr, bufPtr) {
            argv.forEach((arg, i) => {
                view().setUint32(argvPtr + 4 * i, bufPtr, true);
                bytes().set(arg, bufPtr);
                bufPtr += arg.length;
            });
            return ERRNO_SUCCESS;
        },

        fd_write(fd, iovs, iovsLen, nwrittenPtr) {
            const chunks = output[fd] ?? files.get(open.get(fd));
            let written = 0;

            if (!chunks) {
                return ERRNO_BADF;
            }
            for (let i = 0; i < iovsLen; i++) {
                const ptr = view().getUint32(iovs + 8 * i, true);
                const len = view().getUint32(iovs + 8 * i + 4, true);
                chunks.push(bytes().slice(ptr, ptr + len));
                written += len;
            }
            view().setUint32(nwrittenPtr, written, true);
            return ERRNO_SUCCESS;
        },

        fd_read(fd, iovs, iovsLen, nreadPtr) {
            view().setUint32(nreadPtr, 0, true);
            return ERRNO_SUCCESS;
        },

        fd_seek() {
            return ERRNO_SPIPE;
        },

        fd_close(fd) {
            open.delete(fd);
            return ERRNO_SUCCESS;
        },

        fd_fdstat_get(fd, ptr) {
            let type;

            if (fd <= 2) {
                type = FILETYPE_CHARACTER_DEVICE;
            } else if (fd === OUT_DIR_FD) {
                type = FILETYPE_DIRECTORY;
            } else if (open.has(fd)) {
                type = FILETYPE_REGULAR_FILE;
            } else {
                return ERRNO_BADF;
            }
            view().setUint8(ptr, type);
            view().setUint16(ptr + 2, 0, true);
            view().setBigUint64(ptr + 8, 0xffffffffffffffffn, true);
            view().setBigUint64(ptr + 16, 0xffffffffffffffffn, true);
            return ERRNO_SUCCESS;
        },

        fd_fdstat_set_flags() {
            return ERRNO_SUCCESS;
        },

        fd_prestat_get(fd, ptr) {
            if (fd !== OUT_DIR_FD) {
                return ERRNO_BADF;
            }
            view().setUint8(ptr, 0);
            view().setUint32(ptr + 4, OUT_DIR.length, true);
            return ERRNO_SUCCESS;
        },

        fd_prestat_dir_name(fd, ptr, len) {
            if (fd !== OUT_DIR_FD) {
                return ERRNO_BADF;
            }
            bytes().set(encoder.encode(OUT_DIR).slice(0, len), ptr);
            return ERRNO_SUCCESS;
        },

        path_open(dirFd, dirFlags, pathPtr, pathLen, oflags, rightsBase, rightsInheriting,
                  fdFlags, fdPtr) {
            if (dirFd !== OUT_DIR_FD) {
                return ERRNO_BADF;
            }
            const name = decoder.decode(bytes().slice(pathPtr, pathPtr + pathLen));
            const fd = nextFd++;
            open.set(fd, name);
            files.set(name, []);
            view().setUint32(fdPtr, fd, true);
            return ERRNO_SUCCESS;
        },

        proc_exit(code) {
            throw new Exit(code);
        },
    };

    const instance = await WebAssembly.instantiate(module, { wasi_snapshot_preview1: wasi });
    let status = 0;

    memory = instance.exports.memory;
    try {
        instance.exports._start();
    } catch (e) {
        if (!(e instanceof Exit)) {
            throw e;
        }
        status = e.code;
    }

    const text = (chunks) => {
        const all = new Uint8Array(chunks.reduce((sum, chunk) => sum + chunk.length, 0));
        let offset = 0;
        for (const chunk of chunks) {
            all.set(chunk, offset);
            offset += chunk.length;
        }
        return decoder.decode(all);
    };

    return {
        status,
        stdout: text(output[1]),
        stderr: text(output[2]),
        files: new Map([...files].map(([name, chunks]) => [name, text(chunks)])),
    };
}

// The directory to give the tool with -o
export const outputDir = OUT_DIR;

// Load the same module in a worker, preserving the asset version in its URL.
export function createWorker() {
    return new Worker(import.meta.url, { type: 'module' });
}

if (typeof DedicatedWorkerGlobalScope !== 'undefined') {
    // Signal the page to retry locally if the module could not be cloned.
    self.onmessageerror = () => self.postMessage(null);
    self.onmessage = async ({ data: { tool, args } }) => {
        try {
            self.postMessage(await runTool(tool, args));
        } catch (e) {
            self.postMessage({ status: 1, stderr: `The generator failed: ${e.message}` });
        }
    };
}
