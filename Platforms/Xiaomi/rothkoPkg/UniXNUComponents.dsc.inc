# Include from the Rothko platform DSC after adding UniXNUPkg to PackagesPath.
[Components]
  UniXNUPkg/Application/UniXNU/UniXNU.inf
  UniXNUPkg/Driver/UniXNUDxe/UniXNUDxe.inf
  rothkoPkg/Drivers/RothkoRamDiskDxe/RothkoRamDiskDxe.inf
  DarwinBootPkg/Driver/DarwinBoot.inf
