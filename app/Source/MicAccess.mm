#include "MicAccess.h"
#import <AVFoundation/AVFoundation.h>

namespace hw {
bool microphoneAllowed(){
    return [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio]==AVAuthorizationStatusAuthorized;
}
void requestMicrophone(std::function<void(bool)> done){
    if([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio]!=AVAuthorizationStatusNotDetermined){
        done(microphoneAllowed());return;
    }
    [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio completionHandler:^(BOOL allowed){
        dispatch_async(dispatch_get_main_queue(),^{done(allowed==YES);});
    }];
}
}
