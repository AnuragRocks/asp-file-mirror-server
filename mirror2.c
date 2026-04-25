// I kept mirror2 almost identical to w26server so redirected clients get the same behavior.
// I changed only the port and mirror identity because that is enough for load balancing.
// I reused the same handlers here so extension/date/size search works after redirect too.

#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 500
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/wait.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <fcntl.h>
#include <ftw.h>
#include <errno.h>
#include <ctype.h>
#include <signal.h>

// I keep these settings together so mirror2 stays aligned with the main server.

#define MAXIMUM_COMMAND_BUFFER_SIZE 1024
#define MAXIMUM_RESPONSE_BUFFER_SIZE 8192
#define MAXIMUM_DIRECTORY_ENTRIES 500
#define SERVER_LISTEN_BACKLOG 10
// I moved the counter to $HOME so all three servers on different machines
// can share it via NFS instead of each machine having its own /tmp copy.
char sharedConnectionCounterFilePath[512] = {0};

void initSharedCounterPath(void);
#define TEMPORARY_TAR_ARCHIVE_PATH "/tmp/temp.tar.gz"
#define MIRROR_SERVER_IDENTIFIER "mirror2"

 // I keep these global variables because the handlers need shared search state.

 int totalClientConnectionsHandledByThisServer = 0;
int fileSearchCompletedFlag = 0;
char *matchingFilesPathCollectionArray[MAXIMUM_DIRECTORY_ENTRIES];
int matchingFilesCount = 0;
long activeMinimumSizeForSearch = 0;
long activeMaximumSizeForSearch = 0;
char *activeExtensionSearchTerms[3] = {NULL, NULL, NULL};
int activeExtensionSearchCount = 0;
time_t activeDateSearchCutoffTimestamp = 0;
int currentTreeWalkFileDescriptor = -1;
char searchResultFilePath[4096] = "";
struct stat searchResultFileStatInfo;

 // I use this structure because directory names and timestamps belong together here.

 typedef struct {
    char directoryName[256];
    time_t creationTime;
} DirectoryEntryWithTimestamp;

 // I reuse the same function layout as w26server.c so mirror2 behaves the same way.

 int acquireGlobalConnectionNumber(void);
int determineWhichServerShouldHandleConnection(int connectionNumber);
void crequest(int connectedClientSocketDescriptor);
void handleDirlistAlphabetical(int connectedClientSocketDescriptor);
void handleDirlistByCreationTime(int connectedClientSocketDescriptor);
void handleFileNameSearch(int connectedClientSocketDescriptor, char *targetFileName);
void handleFileSizeRangeSearch(int connectedClientSocketDescriptor, 
                                long minimumFileSizeInBytes, 
                                long maximumFileSizeInBytes);
void handleFileTypeExtensionSearch(int connectedClientSocketDescriptor, 
                                     char **extensionListArray, 
                                     int numberOfExtensions);
void handleFilesCreatedBeforeDate(int connectedClientSocketDescriptor, 
                                    char *cutoffDateString);
void handleFilesCreatedAfterDate(int connectedClientSocketDescriptor, 
                                   char *cutoffDateString);
char *formatFilePermissionsAsString(mode_t filePermissionMode);
void trimWhitespaceFromString(char *inputString);
int compareDirectoriesByName(const void *firstDirectory, const void *secondDirectory);
int compareDirectoriesByCreationTime(const void *firstDirectory, const void *secondDirectory);
int fileTreeWalkCallbackForSizeRangeSearch(const char *filePath, 
                                            const struct stat *fileStatistics, 
                                            int fileTypeFlag, 
                                            struct FTW *ftwStructure);
int fileTreeWalkCallbackForExtensionSearch(const char *filePath,
                                            const struct stat *fileStatistics,
                                            int fileTypeFlag,
                                            struct FTW *ftwStructure);
int fileTreeWalkCallbackForDateBeforeSearch(const char *filePath,
                                             const struct stat *fileStatistics,
                                             int fileTypeFlag,
                                             struct FTW *ftwStructure);
int fileTreeWalkCallbackForDateAfterSearch(const char *filePath,
                                            const struct stat *fileStatistics,
                                            int fileTypeFlag,
                                            struct FTW *ftwStructure);


 // I initialize the shared counter path at runtime so it uses $HOME.
void initSharedCounterPath(void) {
    char *home = getenv("HOME");
    if (home == NULL) home = "/tmp";
    snprintf(sharedConnectionCounterFilePath, sizeof(sharedConnectionCounterFilePath),
             "%s/.w26_connection_counter.txt", home);
}

 // I manage the shared counter file the same way as w26server.c so connection order stays predictable.

 int acquireGlobalConnectionNumber(void) {
    int counterFileDescriptor;
    int globalConnectionNumber = 1;
    
    counterFileDescriptor = open(sharedConnectionCounterFilePath, 
                                  O_CREAT | O_RDWR, 
                                  S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH);
    
    if (counterFileDescriptor < 0) {
        perror("ERROR: Failed to open shared counter file");
        exit(EXIT_FAILURE);
    }
    
    struct flock lockConfiguration = {0};
    lockConfiguration.l_type = F_WRLCK;
    lockConfiguration.l_whence = SEEK_SET;
    lockConfiguration.l_start = 0;
    lockConfiguration.l_len = 0;
    
    if (fcntl(counterFileDescriptor, F_SETLK, &lockConfiguration) == -1) {
        perror("ERROR: Failed to acquire lock on counter file");
        close(counterFileDescriptor);
        exit(EXIT_FAILURE);
    }
    
    char counterValueBuffer[32] = {0};
    ssize_t bytesRead = read(counterFileDescriptor, counterValueBuffer, sizeof(counterValueBuffer) - 1);
    
    if (bytesRead > 0) {
        globalConnectionNumber = atoi(counterValueBuffer) + 1;
    }
    
    lseek(counterFileDescriptor, 0, SEEK_SET);
    snprintf(counterValueBuffer, sizeof(counterValueBuffer), "%d", globalConnectionNumber);
    
    if (write(counterFileDescriptor, counterValueBuffer, strlen(counterValueBuffer)) < 0) {
        perror("ERROR: Failed to write to counter file");
        close(counterFileDescriptor);
        exit(EXIT_FAILURE);
    }
    
    lockConfiguration.l_type = F_UNLCK;
    fcntl(counterFileDescriptor, F_SETLK, &lockConfiguration);
    close(counterFileDescriptor);
    
    return globalConnectionNumber;
}

 // load balancing (Same as w26server.c)

 int determineWhichServerShouldHandleConnection(int connectionNumber) {
    if (connectionNumber <= 2) {
        return 0;
    } else if (connectionNumber <= 4) {
        return 1;
    } else if (connectionNumber <= 6) {
        return 2;
    } else {
        int adjustedIndexForRoundRobin = (connectionNumber - 7) % 3;
        return adjustedIndexForRoundRobin;
    }
}

 // command handler(Same as w26server.c)

 char *formatFilePermissionsAsString(mode_t filePermissionMode) {
    static char permissionStringBuffer[11] = {0};
    
    if (S_ISDIR(filePermissionMode)) {
        permissionStringBuffer[0] = 'd';
    } else if (S_ISLNK(filePermissionMode)) {
        permissionStringBuffer[0] = 'l';
    } else {
        permissionStringBuffer[0] = '-';
    }
    
    permissionStringBuffer[1] = (filePermissionMode & S_IRUSR) ? 'r' : '-';
    permissionStringBuffer[2] = (filePermissionMode & S_IWUSR) ? 'w' : '-';
    permissionStringBuffer[3] = (filePermissionMode & S_IXUSR) ? 'x' : '-';
    permissionStringBuffer[4] = (filePermissionMode & S_IRGRP) ? 'r' : '-';
    permissionStringBuffer[5] = (filePermissionMode & S_IWGRP) ? 'w' : '-';
    permissionStringBuffer[6] = (filePermissionMode & S_IXGRP) ? 'x' : '-';
    permissionStringBuffer[7] = (filePermissionMode & S_IROTH) ? 'r' : '-';
    permissionStringBuffer[8] = (filePermissionMode & S_IWOTH) ? 'w' : '-';
    permissionStringBuffer[9] = (filePermissionMode & S_IXOTH) ? 'x' : '-';
    permissionStringBuffer[10] = '\0';
    
    return permissionStringBuffer;
}

void trimWhitespaceFromString(char *inputString) {
    if (inputString == NULL) return;
    
    int firstNonWhitespaceIndex = 0;
    while (isspace((unsigned char)inputString[firstNonWhitespaceIndex])) {
        firstNonWhitespaceIndex++;
    }
    
    if (firstNonWhitespaceIndex > 0) {
        memmove(inputString, inputString + firstNonWhitespaceIndex, 
                strlen(inputString) - firstNonWhitespaceIndex + 1);
    }
    
    int lastCharacterIndex = strlen(inputString) - 1;
    while (lastCharacterIndex >= 0 && isspace((unsigned char)inputString[lastCharacterIndex])) {
        inputString[lastCharacterIndex] = '\0';
        lastCharacterIndex--;
    }
}

int compareDirectoriesByName(const void *firstDirectory, const void *secondDirectory) {
    const DirectoryEntryWithTimestamp *dir1 = (const DirectoryEntryWithTimestamp *)firstDirectory;
    const DirectoryEntryWithTimestamp *dir2 = (const DirectoryEntryWithTimestamp *)secondDirectory;
    int cmp = strcasecmp(dir1->directoryName, dir2->directoryName);
    if (cmp == 0) {
        return strcmp(dir1->directoryName, dir2->directoryName);
    }
    return cmp;
}

int compareDirectoriesByCreationTime(const void *firstDirectory, const void *secondDirectory) {
    const DirectoryEntryWithTimestamp *dir1 = (const DirectoryEntryWithTimestamp *)firstDirectory;
    const DirectoryEntryWithTimestamp *dir2 = (const DirectoryEntryWithTimestamp *)secondDirectory;
    
    if (dir1->creationTime < dir2->creationTime) return -1;
    if (dir1->creationTime > dir2->creationTime) return 1;
    return 0;
}

int fileTreeWalkCallbackForSizeRangeSearch(const char *filePath, 
                                            const struct stat *fileStatistics, 
                                            int fileTypeFlag, 
                                            struct FTW *ftwStructure) {
    (void)ftwStructure;

    if (fileTypeFlag == FTW_F && fileStatistics != NULL) {
        long fileSizeInBytes = (long)fileStatistics->st_size;
        if (fileSizeInBytes >= activeMinimumSizeForSearch &&
            fileSizeInBytes <= activeMaximumSizeForSearch &&
            matchingFilesCount < MAXIMUM_DIRECTORY_ENTRIES) {
            matchingFilesPathCollectionArray[matchingFilesCount] = strdup(filePath);
            if (matchingFilesPathCollectionArray[matchingFilesCount] != NULL) {
                matchingFilesCount++;
            }
        }
    }

    return 0;
}

void handleDirlistAlphabetical(int connectedClientSocketDescriptor) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }
    
    DIR *homeDirectoryPointer = opendir(serverHomeDirectoryPath);
    if (homeDirectoryPointer == NULL) {
        perror("ERROR: Failed to open home directory");
        send(connectedClientSocketDescriptor, "ERROR: Failed to open home directory", 35, 0);
        return;
    }
    
    DirectoryEntryWithTimestamp alphabeticallySortedDirectoryNamesList[MAXIMUM_DIRECTORY_ENTRIES];
    int directoryCountInHomeFolder = 0;
    
    struct dirent *directoryEntryPointer;
    while ((directoryEntryPointer = readdir(homeDirectoryPointer)) != NULL) {
        if (strcmp(directoryEntryPointer->d_name, ".") == 0 || 
            strcmp(directoryEntryPointer->d_name, "..") == 0) {
            continue;
        }
        
        char fullDirectoryPath[4096];
        snprintf(fullDirectoryPath, sizeof(fullDirectoryPath), "%s/%s", 
                 serverHomeDirectoryPath, directoryEntryPointer->d_name);
        
        struct stat fileStatusInfo;
        if (stat(fullDirectoryPath, &fileStatusInfo) == 0 && S_ISDIR(fileStatusInfo.st_mode)) {
            if (directoryCountInHomeFolder < MAXIMUM_DIRECTORY_ENTRIES) {
                strcpy(alphabeticallySortedDirectoryNamesList[directoryCountInHomeFolder].directoryName,
                       directoryEntryPointer->d_name);
                alphabeticallySortedDirectoryNamesList[directoryCountInHomeFolder].creationTime = 
                    fileStatusInfo.st_mtime;
                directoryCountInHomeFolder++;
            }
        }
    }
    closedir(homeDirectoryPointer);
    
    char responseBuffer[MAXIMUM_RESPONSE_BUFFER_SIZE] = {0};
    
    if (directoryCountInHomeFolder == 0) {
        strcpy(responseBuffer, "No subdirectories found");
    } else {
        qsort(alphabeticallySortedDirectoryNamesList, directoryCountInHomeFolder,
              sizeof(DirectoryEntryWithTimestamp), compareDirectoriesByName);
        
        size_t currentResponseLength = 0;
        for (int i = 0; i < directoryCountInHomeFolder; i++) {
            size_t nameLength = strlen(alphabeticallySortedDirectoryNamesList[i].directoryName);
            size_t extraNewline = (i < directoryCountInHomeFolder - 1) ? 1 : 0;
            if (currentResponseLength + nameLength + extraNewline >= MAXIMUM_RESPONSE_BUFFER_SIZE - 1) {
                break;
            }
            strcat(responseBuffer, alphabeticallySortedDirectoryNamesList[i].directoryName);
            currentResponseLength = currentResponseLength + nameLength;
            if (extraNewline) {
                strcat(responseBuffer, "\n");
                currentResponseLength = currentResponseLength + 1;
            }
        }
    }
    
    send(connectedClientSocketDescriptor, responseBuffer, strlen(responseBuffer), 0);
}

void handleDirlistByCreationTime(int connectedClientSocketDescriptor) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }
    
    DIR *homeDirectoryPointer = opendir(serverHomeDirectoryPath);
    if (homeDirectoryPointer == NULL) {
        perror("ERROR: Failed to open home directory");
        send(connectedClientSocketDescriptor, "ERROR: Failed to open home directory", 35, 0);
        return;
    }
    
    // I collect the directories first so I can sort them before sending anything back.
    DirectoryEntryWithTimestamp timeOrderedDirectoryEntriesList[MAXIMUM_DIRECTORY_ENTRIES];
    int directoryCountInHomeFolder = 0;
    
    struct dirent *directoryEntryPointer;
    while ((directoryEntryPointer = readdir(homeDirectoryPointer)) != NULL) {
        if (strcmp(directoryEntryPointer->d_name, ".") == 0 || 
            strcmp(directoryEntryPointer->d_name, "..") == 0) {
            continue;
        }
        
        char fullDirectoryPath[4096];
        snprintf(fullDirectoryPath, sizeof(fullDirectoryPath), "%s/%s", 
                 serverHomeDirectoryPath, directoryEntryPointer->d_name);
        
        struct stat fileStatusInfo;
        if (stat(fullDirectoryPath, &fileStatusInfo) == 0 && S_ISDIR(fileStatusInfo.st_mode)) {
            if (directoryCountInHomeFolder < MAXIMUM_DIRECTORY_ENTRIES) {
                strcpy(timeOrderedDirectoryEntriesList[directoryCountInHomeFolder].directoryName,
                       directoryEntryPointer->d_name);
                timeOrderedDirectoryEntriesList[directoryCountInHomeFolder].creationTime = 
                    fileStatusInfo.st_mtime;
                directoryCountInHomeFolder++;
            }
        }
    }
    closedir(homeDirectoryPointer);
    
    char responseBuffer[MAXIMUM_RESPONSE_BUFFER_SIZE] = {0};
    
    if (directoryCountInHomeFolder == 0) {
        strcpy(responseBuffer, "No subdirectories found");
    } else {
        // I sort them here so the client sees the same order every time.
        qsort(timeOrderedDirectoryEntriesList, directoryCountInHomeFolder,
              sizeof(DirectoryEntryWithTimestamp), compareDirectoriesByCreationTime);
        
        size_t currentResponseLength = 0;
        for (int i = 0; i < directoryCountInHomeFolder; i++) {
            size_t nameLength = strlen(timeOrderedDirectoryEntriesList[i].directoryName);
            size_t extraNewline = (i < directoryCountInHomeFolder - 1) ? 1 : 0;
            if (currentResponseLength + nameLength + extraNewline >= MAXIMUM_RESPONSE_BUFFER_SIZE - 1) {
                break;
            }
            strcat(responseBuffer, timeOrderedDirectoryEntriesList[i].directoryName);
            currentResponseLength = currentResponseLength + nameLength;
            if (extraNewline) {
                strcat(responseBuffer, "\n");
                currentResponseLength = currentResponseLength + 1;
            }
        }
    }
    
    send(connectedClientSocketDescriptor, responseBuffer, strlen(responseBuffer), 0);
}

// I use this callback during file-name searches to capture the first match.
int fileTreeWalkCallbackForNameSearch(const char *filePath, 
                                       const struct stat *fileStatistics, 
                                       int fileTypeFlag, 
                                       struct FTW *ftwStructure) {
    if (fileSearchCompletedFlag) {
        return 1;
    }
    
    // I only check regular files here.
    if (fileTypeFlag == FTW_F) {
        const char *fileNamePart = filePath + ftwStructure->base;
        if (strcmp(fileNamePart, searchResultFilePath) == 0) {
            strcpy(searchResultFilePath, filePath);
            memcpy(&searchResultFileStatInfo, fileStatistics, sizeof(struct stat));
            fileSearchCompletedFlag = 1;
            return 1;
        }
    }
    
    return 0;
}

// I handle "fn <filename>" by finding the first matching file and returning its details.
void handleFileNameSearch(int connectedClientSocketDescriptor, char *targetFileName) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }
    
    // I reset the shared search state before starting a new lookup.
    fileSearchCompletedFlag = 0;
    strcpy(searchResultFilePath, targetFileName);
    
    // I walk the directory tree to find the file.
    int walkResult = nftw(serverHomeDirectoryPath, fileTreeWalkCallbackForNameSearch, 20, FTW_PHYS);
    (void)walkResult;
    
    char responseBuffer[MAXIMUM_RESPONSE_BUFFER_SIZE] = {0};
    
    if (fileSearchCompletedFlag) {
        // I format the response with the file details.
        long foundFileSizeInBytes = searchResultFileStatInfo.st_size;
        char *foundFilePermissions = formatFilePermissionsAsString(searchResultFileStatInfo.st_mode);
        
        // I convert the timestamp into YYYY-MM-DD format for readability.
        time_t foundFileModificationTime = searchResultFileStatInfo.st_mtime;
        struct tm *timeInfo = localtime(&foundFileModificationTime);
        char foundFileDateString[11];
        strftime(foundFileDateString, sizeof(foundFileDateString), "%Y-%m-%d", timeInfo);
        
        snprintf(responseBuffer, sizeof(responseBuffer),
                 "Filename: %s\nSize: %ld bytes\nDate: %s\nPermissions: %s",
                 targetFileName, foundFileSizeInBytes, foundFileDateString, foundFilePermissions);
    } else {
        strcpy(responseBuffer, "File not found");
    }
    
    send(connectedClientSocketDescriptor, responseBuffer, strlen(responseBuffer), 0);
}

void handleFileSizeRangeSearch(int connectedClientSocketDescriptor, 
                                long minimumFileSizeInBytes, 
                                long maximumFileSizeInBytes) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }

    // I stage the tar file in /tmp so the archive stays separate from the user files.
    char temporaryTarArchivePath[512];
    snprintf(temporaryTarArchivePath, sizeof(temporaryTarArchivePath), "%s/.w26_temp.tar.gz", serverHomeDirectoryPath);
    unlink(temporaryTarArchivePath);

    matchingFilesCount = 0;
    activeMinimumSizeForSearch = minimumFileSizeInBytes;
    activeMaximumSizeForSearch = maximumFileSizeInBytes;

    // I walk the home directory now and collect every file in the requested size range.
    int walkResult = nftw(serverHomeDirectoryPath,
                          fileTreeWalkCallbackForSizeRangeSearch,
                          20,
                          FTW_PHYS);
    (void)walkResult;

    char responseBuffer[MAXIMUM_RESPONSE_BUFFER_SIZE] = {0};

    if (matchingFilesCount == 0) {
        strcpy(responseBuffer, "No file found");
        send(connectedClientSocketDescriptor, responseBuffer, strlen(responseBuffer), 0);
        return;
    }

    char fileListPath[512];
    snprintf(fileListPath, sizeof(fileListPath), "%s/.w26_tar_list.txt", serverHomeDirectoryPath);

    // I write the matching paths into a list so tar can package them in one shot.
    FILE *fileListPointer = fopen(fileListPath, "w");
    if (fileListPointer == NULL) {
        strcpy(responseBuffer, "ERROR: Failed to create file list");
        goto cleanup_size_matches;
    }

    for (int i = 0; i < matchingFilesCount && i < MAXIMUM_DIRECTORY_ENTRIES; i++) {
        fprintf(fileListPointer, "%s\n", matchingFilesPathCollectionArray[i]);
    }
    fclose(fileListPointer);

    char tarArchiveCreationCommand[4096];
    snprintf(tarArchiveCreationCommand,
             sizeof(tarArchiveCreationCommand),
             "tar cPzf '%s' -T '%s'",
             temporaryTarArchivePath,
             fileListPath);

    // I run tar after the list is ready, then send the archive back to the client.
    int tarExecutionResult = system(tarArchiveCreationCommand);
    unlink(fileListPath);
    if (access(temporaryTarArchivePath, F_OK) == 0) {
        FILE *tarFilePointer = fopen(temporaryTarArchivePath, "rb");
        if (tarFilePointer) {
            // I send the file size first so the client knows exactly when to stop reading.
            fseek(tarFilePointer, 0, SEEK_END);
            long tarFileSize = ftell(tarFilePointer);
            rewind(tarFilePointer);
            char fileSizeHeader[64];
            snprintf(fileSizeHeader, sizeof(fileSizeHeader), "FILESIZE %ld\n", tarFileSize);
            send(connectedClientSocketDescriptor, fileSizeHeader, strlen(fileSizeHeader), 0);

            char fileBuffer[4096];
            size_t bytesRead;
            while ((bytesRead = fread(fileBuffer, 1, sizeof(fileBuffer), tarFilePointer)) > 0) {
                send(connectedClientSocketDescriptor, fileBuffer, bytesRead, 0);
            }
            fclose(tarFilePointer);
            unlink(temporaryTarArchivePath);

            for (int i = 0; i < matchingFilesCount; i++) {
                free(matchingFilesPathCollectionArray[i]);
                matchingFilesPathCollectionArray[i] = NULL;
            }
            matchingFilesCount = 0;
            return;
        }
    }
    strcpy(responseBuffer, "ERROR: Failed to create tar archive");

cleanup_size_matches:
    for (int i = 0; i < matchingFilesCount; i++) {
        free(matchingFilesPathCollectionArray[i]);
        matchingFilesPathCollectionArray[i] = NULL;
    }
    matchingFilesCount = 0;

    strcpy(responseBuffer, "No file found");
    send(connectedClientSocketDescriptor, responseBuffer, strlen(responseBuffer), 0);
}

int fileTreeWalkCallbackForExtensionSearch(const char *filePath,
                                            const struct stat *fileStatistics,
                                            int fileTypeFlag,
                                            struct FTW *ftwStructure) {
    (void)fileStatistics;
    (void)ftwStructure;

    if (fileTypeFlag != FTW_F) {
        return 0;
    }

    const char *lastDotPointer = strrchr(filePath, '.');
    if (lastDotPointer == NULL || *(lastDotPointer + 1) == '\0') {
        return 0;
    }

    const char *fileExtension = lastDotPointer + 1;

    for (int i = 0; i < activeExtensionSearchCount; i++) {
        const char *requestedExtension = activeExtensionSearchTerms[i];
        if (requestedExtension == NULL) {
            continue;
        }

        while (*requestedExtension == '.') {
            requestedExtension++;
        }

        if (*requestedExtension == '\0') {
            continue;
        }

        if (strcmp(fileExtension, requestedExtension) == 0) {
            if (matchingFilesCount < MAXIMUM_DIRECTORY_ENTRIES) {
                matchingFilesPathCollectionArray[matchingFilesCount] = strdup(filePath);
                if (matchingFilesPathCollectionArray[matchingFilesCount] != NULL) {
                    matchingFilesCount++;
                }
            }
            break;
        }
    }

    return 0;
}

void handleFileTypeExtensionSearch(int connectedClientSocketDescriptor, 
                                     char **extensionListArray, 
                                     int numberOfExtensions) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }

    matchingFilesCount = 0;
    activeExtensionSearchCount = 0;

    for (int i = 0; i < numberOfExtensions && i < 3; i++) {
        activeExtensionSearchTerms[i] = extensionListArray[i];
        activeExtensionSearchCount++;
    }

    char temporaryTarArchivePath[512];
    snprintf(temporaryTarArchivePath, sizeof(temporaryTarArchivePath), "%s/.w26_temp.tar.gz", serverHomeDirectoryPath);
    unlink(temporaryTarArchivePath);

    int walkResult = nftw(serverHomeDirectoryPath,
                          fileTreeWalkCallbackForExtensionSearch,
                          20,
                          FTW_PHYS);

    if (walkResult < 0) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to search files", 29, 0);
        goto cleanup_extension_matches;
    }

    if (matchingFilesCount == 0) {
        send(connectedClientSocketDescriptor, "No file found", 13, 0);
        goto cleanup_extension_matches;
    }

    char fileListPath[512];
    snprintf(fileListPath, sizeof(fileListPath), "%s/.w26_ext_tar_list.txt", serverHomeDirectoryPath);

    FILE *fileListPointer = fopen(fileListPath, "w");
    if (fileListPointer == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to create file list", 33, 0);
        goto cleanup_extension_matches;
    }

    for (int i = 0; i < matchingFilesCount && i < MAXIMUM_DIRECTORY_ENTRIES; i++) {
        fprintf(fileListPointer, "%s\n", matchingFilesPathCollectionArray[i]);
    }
    fclose(fileListPointer);

    char tarArchiveCreationCommand[4096];
    snprintf(tarArchiveCreationCommand,
             sizeof(tarArchiveCreationCommand),
             "tar cPzf '%s' -T '%s'",
             temporaryTarArchivePath,
             fileListPath);

    int tarExecutionResult = system(tarArchiveCreationCommand);
    unlink(fileListPath);
    if (access(temporaryTarArchivePath, F_OK) == 0) {
        FILE *tarFilePointer = fopen(temporaryTarArchivePath, "rb");
        if (tarFilePointer) {
            // I send the file size first so the client knows exactly when to stop reading.
            fseek(tarFilePointer, 0, SEEK_END);
            long tarFileSize = ftell(tarFilePointer);
            rewind(tarFilePointer);
            char fileSizeHeader[64];
            snprintf(fileSizeHeader, sizeof(fileSizeHeader), "FILESIZE %ld\n", tarFileSize);
            send(connectedClientSocketDescriptor, fileSizeHeader, strlen(fileSizeHeader), 0);

            char fileBuffer[4096];
            size_t bytesRead;
            while ((bytesRead = fread(fileBuffer, 1, sizeof(fileBuffer), tarFilePointer)) > 0) {
                send(connectedClientSocketDescriptor, fileBuffer, bytesRead, 0);
            }
            fclose(tarFilePointer);
            unlink(temporaryTarArchivePath);
            goto cleanup_extension_matches;
        }
    }

    send(connectedClientSocketDescriptor, "ERROR: Failed to create tar archive", 35, 0);

cleanup_extension_matches:
    for (int i = 0; i < matchingFilesCount; i++) {
        free(matchingFilesPathCollectionArray[i]);
        matchingFilesPathCollectionArray[i] = NULL;
    }
    matchingFilesCount = 0;

    for (int i = 0; i < 3; i++) {
        activeExtensionSearchTerms[i] = NULL;
    }
    activeExtensionSearchCount = 0;
}

int fileTreeWalkCallbackForDateBeforeSearch(const char *filePath,
                                             const struct stat *fileStatistics,
                                             int fileTypeFlag,
                                             struct FTW *ftwStructure) {
    (void)ftwStructure;

    if (fileTypeFlag == FTW_F && fileStatistics != NULL) {
        // I use <= here because spec says "date of creation is <= date".
        if (fileStatistics->st_mtime <= activeDateSearchCutoffTimestamp) {
            if (matchingFilesCount < MAXIMUM_DIRECTORY_ENTRIES) {
                matchingFilesPathCollectionArray[matchingFilesCount] = strdup(filePath);
                if (matchingFilesPathCollectionArray[matchingFilesCount] != NULL) {
                    matchingFilesCount++;
                }
            }
        }
    }

    return 0;
}

void handleFilesCreatedBeforeDate(int connectedClientSocketDescriptor, 
                                   char *cutoffDateString) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }
    
    int yearValue = 0, monthValue = 0, dayValue = 0;
    if (sscanf(cutoffDateString, "%d-%d-%d", &yearValue, &monthValue, &dayValue) != 3) {
        send(connectedClientSocketDescriptor, "ERROR: Invalid date format. Use YYYY-MM-DD", 43, 0);
        return;
    }

    struct tm cutoffDateTime = {0};
    cutoffDateTime.tm_year = yearValue - 1900;
    cutoffDateTime.tm_mon = monthValue - 1;
    cutoffDateTime.tm_mday = dayValue;
    // I set the cutoff to end of day (23:59:59) so files created any time
    // on the given date are included by the <= comparison.
    cutoffDateTime.tm_hour = 23;
    cutoffDateTime.tm_min = 59;
    cutoffDateTime.tm_sec = 59;

    activeDateSearchCutoffTimestamp = mktime(&cutoffDateTime);
    if (activeDateSearchCutoffTimestamp == (time_t)-1) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to parse date", 27, 0);
        return;
    }

    matchingFilesCount = 0;

    char temporaryTarArchivePath[512];
    snprintf(temporaryTarArchivePath, sizeof(temporaryTarArchivePath), "%s/.w26_temp.tar.gz", serverHomeDirectoryPath);
    unlink(temporaryTarArchivePath);

    int walkResult = nftw(serverHomeDirectoryPath,
                          fileTreeWalkCallbackForDateBeforeSearch,
                          20,
                          FTW_PHYS);
    if (walkResult < 0) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to search files", 29, 0);
        goto cleanup_date_before_matches;
    }

    if (matchingFilesCount == 0) {
        send(connectedClientSocketDescriptor, "No file found", 13, 0);
        goto cleanup_date_before_matches;
    }

    char fileListPath[512];
    snprintf(fileListPath, sizeof(fileListPath), "%s/.w26_date_before_list.txt", serverHomeDirectoryPath);

    FILE *fileListPointer = fopen(fileListPath, "w");
    if (fileListPointer == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to create file list", 33, 0);
        goto cleanup_date_before_matches;
    }

    for (int i = 0; i < matchingFilesCount && i < MAXIMUM_DIRECTORY_ENTRIES; i++) {
        fprintf(fileListPointer, "%s\n", matchingFilesPathCollectionArray[i]);
    }
    fclose(fileListPointer);

    char tarArchiveCreationCommand[4096];
    snprintf(tarArchiveCreationCommand,
             sizeof(tarArchiveCreationCommand),
             "tar cPzf '%s' -T '%s'",
             temporaryTarArchivePath,
             fileListPath);

    int tarExecutionResult = system(tarArchiveCreationCommand);
    unlink(fileListPath);
    if (access(temporaryTarArchivePath, F_OK) == 0) {
        FILE *tarFilePointer = fopen(temporaryTarArchivePath, "rb");
        if (tarFilePointer) {
            // I send the file size first so the client knows exactly when to stop reading.
            fseek(tarFilePointer, 0, SEEK_END);
            long tarFileSize = ftell(tarFilePointer);
            rewind(tarFilePointer);
            char fileSizeHeader[64];
            snprintf(fileSizeHeader, sizeof(fileSizeHeader), "FILESIZE %ld\n", tarFileSize);
            send(connectedClientSocketDescriptor, fileSizeHeader, strlen(fileSizeHeader), 0);

            char fileBuffer[4096];
            size_t bytesRead;
            while ((bytesRead = fread(fileBuffer, 1, sizeof(fileBuffer), tarFilePointer)) > 0) {
                send(connectedClientSocketDescriptor, fileBuffer, bytesRead, 0);
            }
            fclose(tarFilePointer);
            unlink(temporaryTarArchivePath);
            goto cleanup_date_before_matches;
        }
    }

    send(connectedClientSocketDescriptor, "ERROR: Failed to create tar archive", 35, 0);

cleanup_date_before_matches:
    for (int i = 0; i < matchingFilesCount; i++) {
        free(matchingFilesPathCollectionArray[i]);
        matchingFilesPathCollectionArray[i] = NULL;
    }
    matchingFilesCount = 0;
}

int fileTreeWalkCallbackForDateAfterSearch(const char *filePath,
                                            const struct stat *fileStatistics,
                                            int fileTypeFlag,
                                            struct FTW *ftwStructure) {
    (void)ftwStructure;

    if (fileTypeFlag == FTW_F && fileStatistics != NULL) {
        // I use >= here because spec says "date of creation is >= date".
        if (fileStatistics->st_mtime >= activeDateSearchCutoffTimestamp) {
            if (matchingFilesCount < MAXIMUM_DIRECTORY_ENTRIES) {
                matchingFilesPathCollectionArray[matchingFilesCount] = strdup(filePath);
                if (matchingFilesPathCollectionArray[matchingFilesCount] != NULL) {
                    matchingFilesCount++;
                }
            }
        }
    }

    return 0;
}

void handleFilesCreatedAfterDate(int connectedClientSocketDescriptor, 
                                  char *cutoffDateString) {
    char *serverHomeDirectoryPath = getenv("HOME");
    if (serverHomeDirectoryPath == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Could not determine home directory", 41, 0);
        return;
    }
    
    int yearValue = 0, monthValue = 0, dayValue = 0;
    if (sscanf(cutoffDateString, "%d-%d-%d", &yearValue, &monthValue, &dayValue) != 3) {
        send(connectedClientSocketDescriptor, "ERROR: Invalid date format. Use YYYY-MM-DD", 43, 0);
        return;
    }

    struct tm cutoffDateTime = {0};
    cutoffDateTime.tm_year = yearValue - 1900;
    cutoffDateTime.tm_mon = monthValue - 1;
    cutoffDateTime.tm_mday = dayValue;
    // I set the cutoff to start of day (00:00:00) so files created any time
    // on the given date are included by the >= comparison.
    cutoffDateTime.tm_hour = 0;
    cutoffDateTime.tm_min = 0;
    cutoffDateTime.tm_sec = 0;

    activeDateSearchCutoffTimestamp = mktime(&cutoffDateTime);
    if (activeDateSearchCutoffTimestamp == (time_t)-1) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to parse date", 27, 0);
        return;
    }

    matchingFilesCount = 0;

    char temporaryTarArchivePath[512];
    snprintf(temporaryTarArchivePath, sizeof(temporaryTarArchivePath), "%s/.w26_temp.tar.gz", serverHomeDirectoryPath);
    unlink(temporaryTarArchivePath);

    int walkResult = nftw(serverHomeDirectoryPath,
                          fileTreeWalkCallbackForDateAfterSearch,
                          20,
                          FTW_PHYS);
    if (walkResult < 0) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to search files", 29, 0);
        goto cleanup_date_after_matches;
    }

    if (matchingFilesCount == 0) {
        send(connectedClientSocketDescriptor, "No file found", 13, 0);
        goto cleanup_date_after_matches;
    }

    char fileListPath[512];
    snprintf(fileListPath, sizeof(fileListPath), "%s/.w26_date_after_list.txt", serverHomeDirectoryPath);

    FILE *fileListPointer = fopen(fileListPath, "w");
    if (fileListPointer == NULL) {
        send(connectedClientSocketDescriptor, "ERROR: Failed to create file list", 33, 0);
        goto cleanup_date_after_matches;
    }

    for (int i = 0; i < matchingFilesCount && i < MAXIMUM_DIRECTORY_ENTRIES; i++) {
        fprintf(fileListPointer, "%s\n", matchingFilesPathCollectionArray[i]);
    }
    fclose(fileListPointer);

    char tarArchiveCreationCommand[4096];
    snprintf(tarArchiveCreationCommand,
             sizeof(tarArchiveCreationCommand),
             "tar cPzf '%s' -T '%s'",
             temporaryTarArchivePath,
             fileListPath);

    int tarExecutionResult = system(tarArchiveCreationCommand);
    unlink(fileListPath);
    if (access(temporaryTarArchivePath, F_OK) == 0) {
        FILE *tarFilePointer = fopen(temporaryTarArchivePath, "rb");
        if (tarFilePointer) {
            // I send the file size first so the client knows exactly when to stop reading.
            fseek(tarFilePointer, 0, SEEK_END);
            long tarFileSize = ftell(tarFilePointer);
            rewind(tarFilePointer);
            char fileSizeHeader[64];
            snprintf(fileSizeHeader, sizeof(fileSizeHeader), "FILESIZE %ld\n", tarFileSize);
            send(connectedClientSocketDescriptor, fileSizeHeader, strlen(fileSizeHeader), 0);

            char fileBuffer[4096];
            size_t bytesRead;
            while ((bytesRead = fread(fileBuffer, 1, sizeof(fileBuffer), tarFilePointer)) > 0) {
                send(connectedClientSocketDescriptor, fileBuffer, bytesRead, 0);
            }
            fclose(tarFilePointer);
            unlink(temporaryTarArchivePath);
            goto cleanup_date_after_matches;
        }
    }

    send(connectedClientSocketDescriptor, "ERROR: Failed to create tar archive", 35, 0);

cleanup_date_after_matches:
    for (int i = 0; i < matchingFilesCount; i++) {
        free(matchingFilesPathCollectionArray[i]);
        matchingFilesPathCollectionArray[i] = NULL;
    }
    matchingFilesCount = 0;
}

 // CLIENT REQUEST HANDLER

 void crequest(int connectedClientSocketDescriptor) {
    char receivedCommandBuffer[MAXIMUM_COMMAND_BUFFER_SIZE];
    char commandCopy[MAXIMUM_COMMAND_BUFFER_SIZE];
    
    while (1) {
        memset(receivedCommandBuffer, 0, sizeof(receivedCommandBuffer));
        ssize_t bytesReceivedFromClient = recv(connectedClientSocketDescriptor, 
                                                receivedCommandBuffer, 
                                                sizeof(receivedCommandBuffer) - 1, 0);
        
        if (bytesReceivedFromClient <= 0) {
            close(connectedClientSocketDescriptor);
            exit(EXIT_SUCCESS);
        }
        
        strcpy(commandCopy, receivedCommandBuffer);
        trimWhitespaceFromString(commandCopy);
        
        if (strncmp(commandCopy, "dirlist -a", 10) == 0) {
            handleDirlistAlphabetical(connectedClientSocketDescriptor);
        } else if (strncmp(commandCopy, "dirlist -t", 10) == 0) {
            handleDirlistByCreationTime(connectedClientSocketDescriptor);
        } else if (strncmp(commandCopy, "fn ", 3) == 0) {
            char targetFileName[256];
            sscanf(commandCopy + 3, "%s", targetFileName);
            handleFileNameSearch(connectedClientSocketDescriptor, targetFileName);
        } else if (strncmp(commandCopy, "fz ", 3) == 0) {
            long minSize, maxSize;
            sscanf(commandCopy + 3, "%ld %ld", &minSize, &maxSize);
            handleFileSizeRangeSearch(connectedClientSocketDescriptor, minSize, maxSize);
        } else if (strncmp(commandCopy, "ft ", 3) == 0) {
            char *extensions[3] = {NULL, NULL, NULL};
            char extensionsCopy[256];
            strcpy(extensionsCopy, commandCopy + 3);
            
            int extensionCount = 0;
            char *token = strtok(extensionsCopy, " ");
            while (token && extensionCount < 3) {
                extensions[extensionCount] = malloc(strlen(token) + 1);
                strcpy(extensions[extensionCount], token);
                extensionCount++;
                token = strtok(NULL, " ");
            }
            
            if (extensionCount > 0) {
                handleFileTypeExtensionSearch(connectedClientSocketDescriptor, extensions, extensionCount);
            }
            
            for (int i = 0; i < extensionCount; i++) {
                free(extensions[i]);
            }
        } else if (strncmp(commandCopy, "fdb ", 4) == 0) {
            char cutoffDateString[11];
            sscanf(commandCopy + 4, "%s", cutoffDateString);
            handleFilesCreatedBeforeDate(connectedClientSocketDescriptor, cutoffDateString);
        } else if (strncmp(commandCopy, "fda ", 4) == 0) {
            char cutoffDateString[11];
            sscanf(commandCopy + 4, "%s", cutoffDateString);
            handleFilesCreatedAfterDate(connectedClientSocketDescriptor, cutoffDateString);
        } else if (strcmp(commandCopy, "quitc") == 0) {
            send(connectedClientSocketDescriptor, "ACK", 3, 0);
            close(connectedClientSocketDescriptor);
            exit(EXIT_SUCCESS);
        } else {
            send(connectedClientSocketDescriptor, "Invalid command", 15, 0);
        }
    }
}

 // MAIN SERVER FUNCTION FOR MIRROR2

 int main(int argumentCount, char *argumentValues[]) {
    //  NOTE: mirror2 can accept port as argument just like w26server,
     // but is typically run with port 8082
    
    // I initialize the counter path first so it points to $HOME instead of /tmp.
    initSharedCounterPath();

    // I set up a SIGCHLD handler so finished child processes get reaped
    // automatically instead of lingering as zombies between connections.
    struct sigaction sigchildAction;
    sigchildAction.sa_handler = SIG_DFL;
    sigemptyset(&sigchildAction.sa_mask);
    sigchildAction.sa_flags = SA_RESTART | SA_NOCLDWAIT;
    sigaction(SIGCHLD, &sigchildAction, NULL);

    int serverPortNumber = 8089; //  Default port for mirror2
    
    //  Allow port override via command-line argument
    if (argumentCount == 2) {
        serverPortNumber = atoi(argumentValues[1]);
    }
    
    if (serverPortNumber <= 0 || serverPortNumber > 65535) {
        fprintf(stderr, "ERROR: Invalid port number. Must be between 1 and 65535\n");
        exit(EXIT_FAILURE);
    }
    
    int serverListeningSocketDescriptor = socket(AF_INET, SOCK_STREAM, 0);
    if (serverListeningSocketDescriptor < 0) {
        perror("ERROR: Failed to create server socket");
        exit(EXIT_FAILURE);
    }
    
    int socketReuseAddressOption = 1;
    if (setsockopt(serverListeningSocketDescriptor, SOL_SOCKET, SO_REUSEADDR,
                   &socketReuseAddressOption, sizeof(socketReuseAddressOption)) < 0) {
        perror("ERROR: Failed to set SO_REUSEADDR");
        close(serverListeningSocketDescriptor);
        exit(EXIT_FAILURE);
    }
    
    struct sockaddr_in serverNetworkAddressConfiguration = {0};
    serverNetworkAddressConfiguration.sin_family = AF_INET;
    serverNetworkAddressConfiguration.sin_addr.s_addr = INADDR_ANY;
    serverNetworkAddressConfiguration.sin_port = htons(serverPortNumber);
    
    if (bind(serverListeningSocketDescriptor, 
             (struct sockaddr *)&serverNetworkAddressConfiguration,
             sizeof(serverNetworkAddressConfiguration)) < 0) {
        perror("ERROR: Failed to bind socket to port");
        close(serverListeningSocketDescriptor);
        exit(EXIT_FAILURE);
    }
    
    if (listen(serverListeningSocketDescriptor, SERVER_LISTEN_BACKLOG) < 0) {
        perror("ERROR: Failed to listen on socket");
        close(serverListeningSocketDescriptor);
        exit(EXIT_FAILURE);
    }
    
    printf("%s is listening on port %d...\n", MIRROR_SERVER_IDENTIFIER, serverPortNumber);
    printf("Waiting for client connections (handles connections 5-6 primarily)...\n");
    
    while (1) {
        struct sockaddr_in connectedClientNetworkAddress = {0};
        socklen_t clientAddressLength = sizeof(connectedClientNetworkAddress);
        
        int incomingClientSocketDescriptor = accept(serverListeningSocketDescriptor,
                                                     (struct sockaddr *)&connectedClientNetworkAddress,
                                                     &clientAddressLength);
        
        if (incomingClientSocketDescriptor < 0) {
            perror("ERROR: Failed to accept client connection");
            continue;
        }
        
        printf("Received connection from %s:%d\n",
               inet_ntoa(connectedClientNetworkAddress.sin_addr),
               ntohs(connectedClientNetworkAddress.sin_port));
        
        // I let the mirror handle each connection directly so redirecting does not happen here.
        pid_t forkedChildProcessId = fork();
        
        if (forkedChildProcessId < 0) {
            perror("ERROR: Failed to fork child process");
            close(incomingClientSocketDescriptor);
            continue;
        }
        
        if (forkedChildProcessId == 0) {
            // I let the child process handle the client request on its own.
            close(serverListeningSocketDescriptor);
            crequest(incomingClientSocketDescriptor);
            exit(EXIT_SUCCESS);
        } else {
            // I keep the parent process accepting new connections in parallel.
            close(incomingClientSocketDescriptor);
            totalClientConnectionsHandledByThisServer++;
            
            // I reap child processes here so finished workers do not linger.
            int reapStatus;
            while (waitpid(-1, &reapStatus, WNOHANG) > 0) {
                // I keep reaping any remaining finished children.
            }
        }
    }
    
    close(serverListeningSocketDescriptor);
    return EXIT_SUCCESS;
}
