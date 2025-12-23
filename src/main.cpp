#include <cstring>
#include <fstream>
#include <iostream>
#include <string>

int currentDirInode{0};

namespace Constants {
constexpr int BLOCK_SIZE{4096};
constexpr int TOTAL_BLOCKS{100};
constexpr int DIRECT_BLOCKS{4};
} // namespace Constants

class Disk {
    std::fstream file;

  public:
    bool open(const std::string& path) {
        file.open(path, std::ios::in | std::ios::out | std::ios::binary);

        return file.is_open();
    }

    static void create(const std::string& path) {
        std::ofstream out(path, std::ios::binary);
        char zero[Constants::BLOCK_SIZE]{0};

        for (int i{0}; i < Constants::TOTAL_BLOCKS; i++) {
            out.write(zero, Constants::BLOCK_SIZE);
        }

        out.close();
    }

    void readBlock(int blockNo, char* buffer) {
        file.seekg(blockNo * Constants::BLOCK_SIZE);
        file.read(buffer, Constants::BLOCK_SIZE);
    }

    void writeBlock(int blockNo, const char* buffer) {
        file.seekp(blockNo * Constants::BLOCK_SIZE);
        file.write(buffer, Constants::BLOCK_SIZE);
        file.flush();
    }
};

struct SuperBlock {
    int magic;
    int totalBlocks;
    int inodeTableBlock;
    int dataBlockStart;

    static void writeSuperblock(Disk& disk) {
        SuperBlock sb;
        sb.magic = 0xCAFEBABE;
        sb.totalBlocks = Constants::TOTAL_BLOCKS;
        sb.inodeTableBlock = 2;
        sb.dataBlockStart = 3;

        char block[Constants::BLOCK_SIZE]{0};
        std::memcpy(block, &sb, sizeof(sb));

        disk.writeBlock(0, block);
    }
};

struct Inode {
    int used;
    int isDir;
    int size;
    int direct[Constants::DIRECT_BLOCKS];

    static int findFreeInode(Inode* inodes, int count) {
        for (int i{1}; i < count; i++) {
            if (!inodes[i].used)
                return i;
        }
        return -1;
    }
};

struct DirEntry {
    int inode;
    char name[28];

    static void createRootDirectory(Disk& disk) {
        char inodeBlock[Constants::BLOCK_SIZE];
        disk.readBlock(2, inodeBlock);

        Inode* inodes{(Inode*)inodeBlock};

        inodes[0].used = 1;
        inodes[0].isDir = 1;
        inodes[0].size = 0;

        for (int i{0}; i < Constants::DIRECT_BLOCKS; i++) {
            inodes[0].direct[i] = -1;
        }

        inodes[0].direct[0] = 3;

        char dirBlock[Constants::BLOCK_SIZE]{0};
        disk.writeBlock(3, dirBlock);

        DirEntry::addDirEntry(disk, inodes[0], 0, ".");
        DirEntry::addDirEntry(disk, inodes[0], 0, "..");

        disk.writeBlock(2, inodeBlock);
    }

    static void addDirEntry(Disk& d, Inode& dir, int inode_no, const std::string& name) {
        char block[Constants::BLOCK_SIZE];
        d.readBlock(dir.direct[0], block);

        DirEntry* e{(DirEntry*)block};
        int idx{dir.size / static_cast<int>(sizeof(DirEntry))};

        e[idx].inode = inode_no;
        strncpy(e[idx].name, name.c_str(), 27);
        e[idx].name[27] = '\0';

        dir.size += sizeof(DirEntry);
        d.writeBlock(dir.direct[0], block);
    }
};

namespace Fs {

void formatFs(const std::string& path) {
    std::cout << "Formatting file system...\n";

    Disk::create(path);

    Disk disk{};
    if (!disk.open(path)) {
        std::cout << "Failed to open disk\n";
        return;
    }

    SuperBlock sb;
    sb.magic = 69696969;
    sb.totalBlocks = Constants::TOTAL_BLOCKS;
    sb.inodeTableBlock = 2;
    sb.dataBlockStart = 3;

    char block[Constants::BLOCK_SIZE]{0};
    memcpy(block, &sb, sizeof(sb));
    disk.writeBlock(0, block);

    Inode inode;
    inode.used = 0;
    inode.isDir = 0;
    inode.size = 0;

    for (int i{0}; i < Constants::DIRECT_BLOCKS; i++) {
        inode.direct[i] = -1;
    }

    char inodeBlock[Constants::BLOCK_SIZE]{0};
    int inodesPerBlock{Constants::BLOCK_SIZE / sizeof(Inode)};

    for (int i{0}; i < inodesPerBlock; i++) {
        memcpy(inodeBlock + i * sizeof(Inode), &inode, sizeof(Inode));
    }

    disk.writeBlock(2, inodeBlock);

    DirEntry::createRootDirectory(disk);
}

int findInDir(Disk& d, int dir_inode, const std::string& name) {
    char ib[Constants::BLOCK_SIZE];
    d.readBlock(2, ib);
    Inode* inodes{(Inode*)ib};

    Inode& dir{inodes[dir_inode]};
    char db[Constants::BLOCK_SIZE];
    d.readBlock(dir.direct[0], db);

    DirEntry* e{(DirEntry*)db};
    int count{dir.size / static_cast<int>(sizeof(DirEntry))};

    for (int i{0}; i < count; i++) {
        if (strcmp(e[i].name, name.c_str()) == 0)
            return e[i].inode;
    }
    return -1;
}

void writeFile(Disk& d, const std::string& name, const std::string& data, int currentDirInode) {
    char ib[Constants::BLOCK_SIZE];
    d.readBlock(2, ib);
    Inode* inodes{(Inode*)ib};

    int ino{findInDir(d, currentDirInode, name)};
    if (ino == -1 || inodes[ino].isDir) {
        std::cout << "Invalid file\n";
        return;
    }

    Inode& f{inodes[ino]};
    f.size = data.size();

    int needed{(static_cast<int>(data.size()) + Constants::BLOCK_SIZE - 1) / Constants::BLOCK_SIZE};
    if (needed > Constants::DIRECT_BLOCKS) {
        std::cout << "File too large\n";
        return;
    }

    for (int i{0}; i < needed; i++) {
        int block{3 + ino + i};
        f.direct[i] = block;

        char buf[Constants::BLOCK_SIZE]{0};
        memcpy(buf, data.data() + i * Constants::BLOCK_SIZE,
               std::min(static_cast<int>(data.size()) - i * Constants::BLOCK_SIZE,
                        Constants::BLOCK_SIZE));
        d.writeBlock(block, buf);
    }

    d.writeBlock(2, ib);
}
} // namespace Fs

namespace Commands {
void ls(Disk& disk, int cwd) {
    char inodeBlock[Constants::BLOCK_SIZE];
    disk.readBlock(2, inodeBlock);

    Inode* inodes{(Inode*)inodeBlock};
    Inode& dir{inodes[cwd]};

    char dirBlock[Constants::BLOCK_SIZE];
    disk.readBlock(dir.direct[0], dirBlock);

    int entries{dir.size / static_cast<int>(sizeof(DirEntry))};
    DirEntry* table{(DirEntry*)dirBlock};

    for (int i{0}; i < entries; i++) {
        std::cout << table[i].name << "\n";
    }
}

void touch(Disk& disk, const std::string& name, int cwd) {
    char inodeBlock[Constants::BLOCK_SIZE];
    disk.readBlock(2, inodeBlock);

    Inode* inodes{(Inode*)inodeBlock};
    int inodes_per_block{Constants::BLOCK_SIZE / sizeof(Inode)};

    int inodeNo{Inode::findFreeInode(inodes, inodes_per_block)};
    if (inodeNo == -1) {
        std::cout << "No free inodes\n";
        return;
    }

    inodes[inodeNo].used = 1;
    inodes[inodeNo].isDir = 0;
    inodes[inodeNo].size = 0;
    for (int i{0}; i < Constants::DIRECT_BLOCKS; i++)
        inodes[inodeNo].direct[i] = -1;

    Inode& dir{inodes[cwd]};

    char dirBlock[Constants::BLOCK_SIZE];
    disk.readBlock(dir.direct[0], dirBlock);

    DirEntry* entries{(DirEntry*)dirBlock};
    int entryCount{dir.size / static_cast<int>(sizeof(DirEntry))};
    entries[entryCount].inode = inodeNo;
    strncpy(entries[entryCount].name, name.c_str(), 27);
    entries[entryCount].name[27] = '\0';
    dir.size += sizeof(DirEntry);

    disk.writeBlock(dir.direct[0], dirBlock);
    disk.writeBlock(2, inodeBlock);
}

void mkdir(Disk& disk, const std::string& name, int cwd) {
    char inodeBlock[Constants::BLOCK_SIZE];
    disk.readBlock(2, inodeBlock);
    Inode* inodes{(Inode*)inodeBlock};

    int inodeNo{Inode::findFreeInode(inodes, Constants::BLOCK_SIZE / sizeof(Inode))};
    if (inodeNo == -1) {
        std::cout << "No free inodes\n";
        return;
    }

    inodes[inodeNo].used = 1;
    inodes[inodeNo].isDir = 1;
    inodes[inodeNo].size = 0;

    for (int i{0}; i < Constants::DIRECT_BLOCKS; i++)
        inodes[inodeNo].direct[i] = -1;

    int dataBlock{3 + inodeNo};
    inodes[inodeNo].direct[0] = dataBlock;

    char empty[Constants::BLOCK_SIZE]{0};
    disk.writeBlock(dataBlock, empty);

    DirEntry::addDirEntry(disk, inodes[inodeNo], inodeNo, ".");
    DirEntry::addDirEntry(disk, inodes[inodeNo], cwd, "..");

    Inode& dir{inodes[cwd]};
    char dirBlock[Constants::BLOCK_SIZE];
    disk.readBlock(dir.direct[0], dirBlock);

    DirEntry* entries{(DirEntry*)dirBlock};
    int idx{dir.size / static_cast<int>(sizeof(DirEntry))};

    entries[idx].inode = inodeNo;
    strncpy(entries[idx].name, name.c_str(), 27);
    entries[idx].name[27] = '\0';

    dir.size += sizeof(DirEntry);

    disk.writeBlock(dir.direct[0], dirBlock);
    disk.writeBlock(2, inodeBlock);
}

bool cd(Disk& disk, const std::string& name, int& cwd) {
    char inodeBlock[Constants::BLOCK_SIZE];
    disk.readBlock(2, inodeBlock);
    Inode* inodes{(Inode*)inodeBlock};

    Inode& dir{inodes[cwd]};

    char dirBlock[Constants::BLOCK_SIZE];
    disk.readBlock(dir.direct[0], dirBlock);

    DirEntry* entries{(DirEntry*)dirBlock};
    int count{dir.size / static_cast<int>(sizeof(DirEntry))};

    for (int i{0}; i < count; i++) {
        if (strcmp(entries[i].name, name.c_str()) == 0) {
            int target{entries[i].inode};

            if (!inodes[target].isDir) {
                std::cout << "Not a directory\n";
                return false;
            }
            cwd = target;
            return true;
        }
    }

    std::cout << "Directory not found\n";
    return false;
}

void pwd(Disk& disk, int cwd) {
    if (cwd == 0) {
        std::cout << "/\n";
        return;
    }

    std::string path;
    int current{cwd};

    while (current != 0) {
        char inodeBlock[Constants::BLOCK_SIZE];
        disk.readBlock(2, inodeBlock);
        Inode* inodes{(Inode*)inodeBlock};

        char dirBlock[Constants::BLOCK_SIZE];
        disk.readBlock(inodes[current].direct[0], dirBlock);

        DirEntry* entries{(DirEntry*)dirBlock};
        int parentInode{entries[1].inode};

        disk.readBlock(inodes[parentInode].direct[0], dirBlock);
        entries = (DirEntry*)dirBlock;
        int count{inodes[parentInode].size / static_cast<int>(sizeof(DirEntry))};

        for (int i{0}; i < count; i++) {
            if (entries[i].inode == current) {
                path = "/" + std::string(entries[i].name) + path;
                break;
            }
        }

        current = parentInode;
    }

    std::cout << (path.empty() ? "/" : path) << "\n";
}

void cat(Disk& d, const std::string& name, int currentDirInode) {
    char ib[Constants::BLOCK_SIZE];
    d.readBlock(2, ib);
    Inode* inodes{(Inode*)ib};

    int ino{Fs::findInDir(d, currentDirInode, name)};
    if (ino == -1 || inodes[ino].isDir) {
        std::cout << "Invalid file\n";
        return;
    }

    Inode& f{inodes[ino]};
    int remaining{f.size};

    for (int i{0}; i < Constants::DIRECT_BLOCKS && remaining > 0; i++) {
        if (f.direct[i] == -1)
            break;

        char buf[Constants::BLOCK_SIZE];
        d.readBlock(f.direct[i], buf);

        int toRead{std::min(remaining, Constants::BLOCK_SIZE)};
        std::cout.write(buf, toRead);
        remaining -= toRead;
    }

    std::cout << "\n";
}
} // namespace Commands

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cout << "Usage: " << argv[0] << " <disk_image>\n";
        return 1;
    }

    std::string diskImagePath{argv[1]};
    Disk disk{};
    if (!disk.open(diskImagePath)) {
        std::cout << "Disk image not found. Creating a new one...\n";
        Fs::formatFs(diskImagePath);
    } else {
        std::cout << "Disk image found and opened successfully.\n";
    }

    while (true) {
        std::cout << "fs> ";
        std::string command;
        std::getline(std::cin, command);

        if (command == "exit") {
            break;
        } else if (command == "format") {
            Fs::formatFs(diskImagePath);
        } else if (command == "ls") {
            Commands::ls(disk, currentDirInode);
        } else if (command.rfind("touch ", 0) == 0) {
            std::string filename{command.substr(6)};
            Commands::touch(disk, filename, currentDirInode);
        } else if (command.rfind("mkdir ", 0) == 0) {
            std::string dirname{command.substr(6)};
            Commands::mkdir(disk, dirname, currentDirInode);
        } else if (command.rfind("cd ", 0) == 0) {
            std::string dirname{command.substr(3)};
            Commands::cd(disk, dirname, currentDirInode);
        } else if (command == "pwd") {
            Commands::pwd(disk, currentDirInode);
        } else if (command.rfind("write ", 0) == 0) {
            size_t firstSpace{command.find(' ', 6)};
            if (firstSpace != std::string::npos) {
                std::string filename{command.substr(6, firstSpace - 6)};
                std::string data{command.substr(firstSpace + 1)};
                Fs::writeFile(disk, filename, data, currentDirInode);
            } else {
                std::cout << "Usage: write <filename> <data>\n";
            }
        } else if (command.rfind("cat ", 0) == 0) {
            std::string filename{command.substr(4)};
            Commands::cat(disk, filename, currentDirInode);
        } else {
            std::cout << "Unknown command: " << command << "\n";
        }
    }

    return 0;
}