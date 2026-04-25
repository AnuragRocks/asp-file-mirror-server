# Data Structures & File Formats Guide

## 🏗️ Data Structures

### **1. DirectoryEntryWithTimestamp**
**Defined in:** w26server.c, mirror1.c, mirror2.c (lines ~74-77)

**Purpose:** Store directory information for sorting

```c
typedef struct {
    char directoryName[256];      // Directory name (max 256 chars)
    time_t creationTime;          // Creation timestamp (seconds since 1970)
} DirectoryEntryWithTimestamp;
```

**Usage Example:**
```c
DirectoryEntryWithTimestamp dirList[MAXIMUM_DIRECTORY_ENTRIES];
int count = 0;

// While reading directories:
struct dirent *entry = readdir(dir);
strcpy(dirList[count].directoryName, entry->d_name);
stat(fullPath, &statInfo);
dirList[count].creationTime = statInfo.st_ctime;
count++;

// Sort alphabetically:
qsort(dirList, count, sizeof(DirectoryEntryWithTimestamp), 
      compareDirectoriesByName);

// Example after sort:
dirList[0] = {"dir_a", 1704009600}
dirList[1] = {"dir_b", 1704300800}
dirList[2] = {"dir_z", 1705603200}
```

---

### **2. struct sockaddr_in**
**Source:** Standard POSIX (netinet/in.h)

**Purpose:** Represent IPv4 socket address

```c
struct sockaddr_in {
    sa_family_t sin_family;       // AF_INET (IPv4)
    in_port_t sin_port;           // Port (network byte order via htons())
    struct in_addr sin_addr;      // IP address (network byte order via inet_pton())
    char sin_zero[8];             // Padding (set to zero)
};
```

**Usage in client:**
```c
struct sockaddr_in serverConfig = {0};
serverConfig.sin_family = AF_INET;
serverConfig.sin_port = htons(5000);  // Convert 5000 to network byte order
inet_pton(AF_INET, "127.0.0.1", &serverConfig.sin_addr);

connect(socket, (struct sockaddr *)&serverConfig, sizeof(serverConfig));
```

---

### **3. struct stat**
**Source:** Standard POSIX (sys/stat.h)

**Purpose:** File metadata (permissions, size, timestamps, etc.)

```c
struct stat {
    mode_t st_mode;       // File permissions & type
    size_t st_size;       // File size in bytes
    time_t st_ctime;      // Creation/change time
    time_t st_mtime;      // Modification time
    time_t st_atime;      // Access time
    uid_t st_uid;         // Owner user ID
    gid_t st_gid;         // Owner group ID
    // ... more fields
};
```

**Usage in server:**
```c
struct stat fileInfo;
stat(filePath, &fileInfo);

// Now access file properties:
long fsize = fileInfo.st_size;              // e.g., 4096
time_t created = fileInfo.st_ctime;         // e.g., 1704009600
mode_t perms = fileInfo.st_mode;            // e.g., 0644

// Check file type:
if (S_ISREG(fileInfo.st_mode)) {            // Regular file
    // ...
} else if (S_ISDIR(fileInfo.st_mode)) {     // Directory
    // ...
}
```

---

### **4. struct flock**
**Source:** Standard POSIX (fcntl.h)

**Purpose:** Describe file lock region for fcntl()

```c
struct flock {
    short l_type;       // F_RDLCK (read), F_WRLCK (write), F_UNLCK (unlock)
    short l_whence;     // SEEK_SET, SEEK_CUR, SEEK_END
    off_t l_start;      // Byte offset in file
    off_t l_len;        // Bytes to lock (0 = until EOF)
    pid_t l_pid;        // PID of process holding lock (read-only)
};
```

**Usage in `acquireGlobalConnectionNumber()`:**
```c
struct flock lockConfig = {0};
lockConfig.l_type = F_WRLCK;       // Write lock (exclusive)
lockConfig.l_whence = SEEK_SET;    // Start from beginning
lockConfig.l_start = 0;            // From byte 0
lockConfig.l_len = 0;              // Lock entire file

fcntl(fileDescriptor, F_SETLK, &lockConfig);
// Now file is locked; other processes block until release

// Read/write counter...

lockConfig.l_type = F_UNLCK;       // Release lock
fcntl(fileDescriptor, F_SETLK, &lockConfig);
```

---

### **5. struct tm**
**Source:** Standard C (time.h)

**Purpose:** Broken-down time representation

```c
struct tm {
    int tm_sec;     // Seconds (0-59)
    int tm_min;     // Minutes (0-59)
    int tm_hour;    // Hours (0-23)
    int tm_mday;    // Day of month (1-31)
    int tm_mon;     // Month (0-11) ← Note: 0=Jan, 11=Dec
    int tm_year;    // Years since 1900
    int tm_wday;    // Day of week (0-6)
    int tm_yday;    // Day of year (0-365)
    int tm_isdst;   // Daylight saving time flag
};
```

**Usage for date conversion in server:**
```c
// User provides "2026-03-15"
struct tm timeStruct = {0};
sscanf(dateString, "%d-%d-%d", 
       &timeStruct.tm_year, &timeStruct.tm_mon, &timeStruct.tm_mday);

// Adjust for C struct tm conventions:
timeStruct.tm_year -= 1900;  // 2026 - 1900 = 126
timeStruct.tm_mon -= 1;      // March (3) - 1 = 2

// Convert to time_t (seconds since 1970):
time_t cutoffTime = mktime(&timeStruct);
// Now can compare: file.st_ctime < cutoffTime (for "fdb")
```

---

### **6. struct dirent**
**Source:** Standard POSIX (dirent.h)

**Purpose:** Directory entry information

```c
struct dirent {
    ino_t d_ino;            // Inode number (often unused)
    char d_name[256];       // Filename (null-terminated)
    unsigned char d_type;   // File type (DT_REG, DT_DIR, etc.)
    // More fields may exist depending on OS
};
```

**Usage in `handleDirlistAlphabetical()`:**
```c
DIR *dirPtr = opendir(homePath);
struct dirent *entry;

while ((entry = readdir(dirPtr)) != NULL) {
    // Skip "." and ".."
    if (entry->d_name[0] == '.') continue;
    
    printf("Found: %s\n", entry->d_name);  // "Documents", ".bashrc", etc.
}

closedir(dirPtr);
```

---

### **7. struct FTW**
**Source:** Standard POSIX (ftw.h)

**Purpose:** File tree walk context

```c
struct FTW {
    int base;       // Offset of filename in path
    int level;      // Depth in tree (0 = root)
};
```

**Usage in callbacks:**
```c
int myCallback(const char *filePath, const struct stat *stat,
               int flags, struct FTW *ftwInfo) {
    // filePath: "/home/user/dir/subdir/file.txt"
    // ftwInfo->base: 27 (offset where "file.txt" starts)
    // ftwInfo->level: 2 (depth)
    
    // Extract just the filename:
    const char *filename = filePath + ftwInfo->base;
    // filename = "file.txt"
    
    return 0;  // Continue walk
}
```

---

## 📁 File Formats & Storage

### **1. Shared Counter File: `~/.w26_connection_counter.txt`**

**Path:** Constructed at runtime via `initSharedCounterPath()`
```
getenv("HOME") + "/.w26_connection_counter.txt"
Example: "/home/prabhjot/.w26_connection_counter.txt"
```

**Content Format:** Plain ASCII number

**Examples:**
```
File Content (hexdump):
30 0a           → "0\n" (initial)
31 0a           → "1\n" (after 1st connection)
35 0a           → "5\n" (after 5th connection)
31 32 0a        → "12\n" (after 12 connections)
```

**Lifecycle:**
```
1. w26server startup:
   resetSharedConnectionCounterForFreshStart()
   └─ Write "0"
   └─ File: "0"

2. Client connection #1:
   all servers running, share this file
   w26server acquireGlobalConnectionNumber()
   └─ Read "0", increment, write "1"
   └─ File: "1", Returns 1

3. Client connection #2:
   w26server acquireGlobalConnectionNumber()
   └─ Read "1", increment, write "2"
   └─ File: "2", Returns 2

4. Client connection #3:
   mirror1 acquireGlobalConnectionNumber()
   (w26server's fork is blocked on another client)
   └─ Read "2", increment, write "3"
   └─ File: "3", Returns 3
```

**Why Not Just Use In-Memory Counter?**
```
If counter was only in memory per process:
  w26server memory: count = 2
  mirror1 memory: count = 0  ← Different!
  mirror2 memory: count = 0  ← Different!
  
Result: Multiple servers think they're connection #1
        Load balancing breaks!

With shared file:
  All servers see: 2
  Next incrementor gets: 3
  Deterministic order maintained!
```

---

### **2. Temporary Tar List File: `~/.w26_tar_list.txt`**

**Path:** `$HOME/.w26_tar_list.txt`

**Content Format:** One file path per line (newline-separated)

**Example (for "fz 1000 5000"):**
```
/home/prabhjot/file1.txt
/home/prabhjot/dir1/document.pdf
/home/prabhjot/dir2/image.jpg
/home/prabhjot/.bashrc
```

**Usage:**
```bash
# Server writes list to file
# Then executes:
tar czf ~/.w26_temp.tar.gz --files-from ~/.w26_tar_list.txt

# Tar reads this list and compresses each file
# Result: archive with 4 files
```

**Lifetime:**
```
1. Created: During handleFileSizeRangeSearch()
2. Populated: fopen(), fprintf() for each matching file
3. Used: system() tar command
4. Deleted: unlink(listFilePath) immediately after
5. Why delete? Keep filesystem clean; file is temporary
```

---

### **3. Temporary Tar Archive: `~/.w26_temp.tar.gz`**

**Path:** `$HOME/.w26_temp.tar.gz`

**Format:** gzip-compressed tar archive (Binary)

**Example Hex Dump:**
```
1f 8b 08 00    ← gzip magic number
   ... (binary data)
```

**Creation:**
```c
snprintf(tarCmd, 4096,
         "cd %s && tar czf .w26_temp.tar.gz --files-from .w26_tar_list.txt",
         homeDir);
system(tarCmd);
```

**Transfer to Client:**
```
1. Server: Get tar file size
   └─ fstat(tarFile) → st_size (e.g., 5432 bytes)

2. Server: Send "FILESIZE" header
   └─ snprintf("FILESIZE 5432\n")
   └─ send(socket, "FILESIZE 5432\n...")

3. Client: Receive header
   └─ sscanf(buffer, "FILESIZE %ld", &expectedSize)
   └─ expectedSize = 5432

4. Server: Send binary tar data
   └─ Loop: read(tarFile, buffer, 4096)
   └─ send(socket, buffer, bytesRead)

5. Client: Receive binary data
   └─ Loop while bytes < 5432:
      └─ recv(socket, buffer, 4096)
      └─ fwrite(buffer, 1, bytesReceived, outputFile)

6. Client: Extract archive
   └─ system("cd ~/project && tar xzf temp.tar.gz")
   └─ Files now in ~/project/
```

**Cleanup:**
```c
unlink(tarPath);  // Delete archiveafter transmission
```

---

### **4. Client Project Directory: `~/project/`**

**Purpose:** Store downloaded files from server

**Created by:** `createProjectDirectoryIfNotExists()` at client startup

**Structure:**
```
~/project/
  ├─ temp.tar.gz        (Downloaded archive, persistent)
  ├─ extracted_file1    (Files from archive)
  ├─ extracted_file2
  └─ ...
```

**Permissions:** 0755 (rwxr-xr-x)

**Lifetime:** Persists across multiple client invocations

---

### **5. Network Message Formats**

#### **Command Messages: Client → Server**
```
Format: Plain ASCII text, null-terminated or line-terminated

Examples:
  "dirlist -a"
  "fn important.txt"
  "fz 1000 5000"
  "ft c h txt"
  "fdb 2026-03-15"
  "fda 2026-01-01"
  "quitc"

Sent via:
  send(socket, command, strlen(command), 0)
```

#### **Response Type 1: Text Response**
```
Format: Plain ASCII, prefixed with message type

Example (dirlist -a):
  "Directory listing (alphabetical):
   dirA (created: 2026-01-01 12:34:56)
   dirB (created: 2026-02-15 08:22:10)
   dirC (created: 2026-03-10 14:45:33)"
```

#### **Response Type 2: Redirect Response**
```
Format: "REDIRECT <hostname> <port>"

Example:
  "REDIRECT 127.0.0.1 5001"
  ├─ REDIRECT: Magic word
  ├─ 127.0.0.1: Server hostname/IP
  └─ 5001: Port number

Parsed by client:
  sscanf(buffer, "REDIRECT %s %d", hostname, &port)
  └─ hostname = "127.0.0.1"
  └─ port = 5001
```

#### **Response Type 3: File Transfer Response**
```
Format: "FILESIZE <bytes>\n" + binary tar data

Example Structure:
  [ASCII Header]        [Binary Tar Data]
  "FILESIZE 5432\n"  +  [4096 bytes gzip] + [1336 bytes gzip]
         ↑                        ↑
    Text part               Binary part

Parsing:
  1. recv() up to 8192 bytes
  2. sscanf("FILESIZE %ld", &expectedSize)
     └─ expectedSize = 5432
  
  3. Find where binary data starts (after first '\n')
     └─ tarDataStart = strchr(buffer, '\n') + 1
  
  4. Write initial bytes from first recv()
  
  5. Loop: recv() remaining bytes until total == expectedSize
```

---

## 🔐 Global Variable Lifecycle

### **In w26server.c/mirror1.c/mirror2.c:**

```
                    Server Startup
                          ↓
        initSharedCounterPath()
                          ↓
    [Initialize path string: /home/.../.w26_connection_counter.txt]
                          ↓
        resetSharedConnectionCounterForFreshStart()
                          ↓
    [Write "0" to counter file]
                          ↓
            Accept first connection
                          ↓
        acquireGlobalConnectionNumber()
                          ↓
    [Lock file, read "0", write "1"]
        configuredMirror1Port = 5001
        configuredMirror2Port = 5002
                          ↓
        determineWhichServerShouldHandleConnection(1)
                          ↓
                    [Returns 0]
                          ↓
                    fork() → child
                          ↓
                crequest(clientSocket)
                          ↓
        [Initialize search variables]
        fileSearchCompletedFlag = 0
        matchingFilesCount = 0
        activeMinimumSizeForSearch = 0
        activeMaximumSizeForSearch = 0
                          ↓
            [Receive & process command]
                          ↓
        [Handler functions modify global vars]
        activeMinimumSizeForSearch = 1000
        activeMaximumSizeForSearch = 5000
                          ↓
        nftw() → callbacks  
                          ↓
        [Callbacks populate:]
        matchingFilesPathCollectionArray[]
        matchingFilesCount = N
                          ↓
        [Build & send response]
                          ↓
            [Child cleanup & exit]
                          ↓
        Parent: reaps child via waitpid()
                          ↓
            [Globals reset for next client]
```

### **In client.c:**

```
            Client Startup
                  ↓
              main()
                  ↓
        [Initialize]
        redirectHostname[256] = {0}
        redirectPort = -1
        commandToResendAfterRedirect[] = {0}
        hasCommandToResend = 0
                  ↓
          createProjectDirectoryIfNotExists()
                  ↓
              socket()
                  ↓
              connect() to w26server
                  ↓
            Main Command Loop
                  ↓
        strcpy(commandToResendAfterRedirect, userCommand)
        hasCommandToResend = 1
                  ↓
              send() command
                  ↓
        receiveAndHandleServerResponse()
                  ↓
    ┌────────────┼────────────┐
    ↓            ↓            ↓
 REDIRECT      FILESIZE      TEXT
    │            │            │
    ↓            ↓            ↓
Set:         Extract&      Print
redirect     Download
Hostname
redirectPort
shouldReconnect=1

    ↓
[If redirect: close() & reconnect to redirectHostname:redirectPort]
    ↓
[Resend command from commandToResendAfterRedirect]
    ↓
[Continue loop]
```

---

## 📊 Memory Layout Example

### **Array: matchingFilesPathCollectionArray**

```
When handling "fz 1000 5000" for directory with 400 files:

[0] → heap allocated: "/home/user/file1.txt"
[1] → heap allocated: "/home/user/dir/doc.pdf"
[2] → heap allocated: "/home/user/archive.tar"
... (more matches)
[47] → heap allocated: "/home/user/config.ini"
[48] → NULL (uninitialized)
... (more NULLs)
[499] → NULL

Max entries: 500 (MAXIMUM_DIRECTORY_ENTRIES)
Actual matches: 48
matchingFilesCount = 48
```

**Cleanup:**
```c
for (int i = 0; i < matchingFilesCount; i++) {
    free(matchingFilesPathCollectionArray[i]);
    matchingFilesPathCollectionArray[i] = NULL;
}
matchingFilesCount = 0;
```

---

## 🔄 Data Flow Example: Complete "fz 1000 5000"

```
CLIENT SIDE
└─ User: "fz 1000 5000"
└─ validateCommandSyntax()
   ├─ parseIntegerFromString("1000") → 1000L ✓
   ├─ parseIntegerFromString("5000") → 5000L ✓
   └─ Verify: 1000 ≤ 5000 ✓
└─ send(socket, "fz 1000 5000\0")
└─ receiveAndHandleServerResponse()
   ├─ recv() → reads "FILESIZE 12345\n..."
   ├─ Set to binary mode download
   └─ Write 12345 bytes to ~/project/temp.tar.gz
   └─ system("tar xzf ...") → extracts files
   └─ printf("Archive extracted successfully")

SERVER SIDE
└─ recv(socket) → "fz 1000 5000\0"
└─ handleFileSizeRangeSearch(socket, 1000, 5000)
   ├─ Set globals:
   │  ├─ activeMinimumSizeForSearch = 1000
   │  ├─ activeMaximumSizeForSearch = 5000
   │  └─ matchingFilesCount = 0
   │
   ├─ nftw(HOME, fileTreeWalkCallbackForSizeRangeSearch, ...)
   │  └─ For each file in HOME tree:
   │     └─ fileTreeWalkCallbackForSizeRangeSearch(filePath, stat, ...)
   │        ├─ Get st_size from stat
   │        ├─ If 1000 ≤ st_size ≤ 5000:
   │        │  └─ matchingFilesPathCollectionArray[count] = strdup(filePath)
   │        │  └─ ++matchingFilesCount
   │        └─ Return 0 (continue walking)
   │
   ├─ if (matchingFilesCount == 0):
   │  └─ send(socket, "No files in range", ...)
   │  └─ return
   │
   ├─ Open ~/.w26_tar_list.txt for writing
   ├─ For each file in matchingFilesPathCollectionArray:
   │  └─ fprintf(file, "%s\n", filePath)
   │
   ├─ system("tar czf ~/.w26_temp.tar.gz --files-from ~/.w26_tar_list.txt")
   ├─ stat(~/.w26_temp.tar.gz) → st_size = 12345
   │
   ├─ snprintf(header, "FILESIZE 12345\n")
   ├─ send(socket, header)
   │
   ├─ fopen(~/.w26_temp.tar.gz, "rb")
   ├─ while (bytes to read > 0):
   │  ├─ fread(buffer, 1, 4096)
   │  └─ send(socket, buffer, bytesRead)
   ├─ fclose()
   │
   ├─ unlink(~/.w26_temp.tar.gz)
   ├─ unlink(~/.w26_tar_list.txt)
   │
   └─ Free matchingFilesPathCollectionArray[]
```

This comprehensive guide should give you complete understanding of all data structures, file formats, and how they interact throughout the system!

