#import <Foundation/Foundation.h>
#import "kernel_collection_builder.h"

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        if (argc < 5 || argc % 2 == 0) return 2;
        struct BuildOptions_v1 opt = {1, auxKC, stripNone, CFSTR("arm64e"), false};
        struct KernelCollectionBuilder *builder = createKernelCollectionBuilder(&opt);
        if (!builder) return 1;
        NSMutableArray *inputs = [NSMutableArray array];
        NSString *basePath = @(argv[1]);
        NSData *base = [NSData dataWithContentsOfFile:basePath];
        if (!base || !addCollectionFile(builder, (__bridge CFStringRef)basePath, (__bridge CFDataRef)base, baseKC)) return 1;
        [inputs addObject:base];
        bool ok = true;
        for (int i = 3; i+1 < argc; i+=2) {
            NSString *path = @(argv[i]);
            NSDictionary *plist = [NSDictionary dictionaryWithContentsOfFile:[path stringByAppendingPathComponent:@"Contents/Info.plist"]];
            NSData *thin = [NSData dataWithContentsOfFile:@(argv[i+1])];
            if (!plist || !thin) return 1;
            NSArray *dependencies = [plist[@"OSBundleLibraries"] allKeys];
            NSString *imgPath = [[path stringByAppendingPathComponent:@"Contents/MacOS"] stringByAppendingPathComponent:plist[@"CFBundleExecutable"]];
            [inputs addObjectsFromArray:@[plist, thin, dependencies, imgPath, path]];
            struct KextFileData_v1 file = {1, (__bridge CFStringRef)imgPath, (__bridge CFDataRef)thin,
                (__bridge CFArrayRef)dependencies, (__bridge CFStringRef)plist[@"CFBundleIdentifier"],
                (__bridge CFStringRef)path, (__bridge CFDictionaryRef)plist, binaryStripNone};
            if (!addKextDataFile(builder, &file)) { ok = false; break; }
        }
        if (ok) ok = runKernelCollectionBuilder(builder);
        uint64_t count = 0;
        const char *const *err = getErrors(builder, &count);
        for (uint64_t i=0; i<count; ++i) fprintf(stderr,"%s\n",err[i]);
        CFDictionaryRef details = getKextErrors(builder);
        if (details) CFShow(details);
        if (ok) {
            const struct CollectionFileResult_v1 *const *results = getCollectionFileResults(builder, &count);
            ok = count == 1 && [(__bridge NSData *)results[0]->data writeToFile:@(argv[2]) atomically:YES];
        }
        destroyKernelCollectionBuilder(builder);
        (void)inputs.count;
        return ok ? 0 : 1;
    }
}
