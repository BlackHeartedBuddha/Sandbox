#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/videodev2.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/select.h>

#include <iostream>
#include <cstring>
#include <vector>
#include <jpeglib.h>

#define WIDTH 640
#define HEIGHT 480
#define TCP_PORT 8080
#define JPEG_QUALITY 60
#define BUFFER_COUNT 4

struct buffer {
    void* start;
    size_t length;
};

int clamp(int val) {
    return val < 0 ? 0 : (val > 255 ? 255 : val);
}

int main() {
    const char* device = "/dev/video0";
    int fd = open(device, O_RDWR);
    if (fd < 0) { perror("open"); return 1; }

    v4l2_format fmt{};
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = WIDTH;
    fmt.fmt.pix.height = HEIGHT;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
    fmt.fmt.pix.field = V4L2_FIELD_NONE;
    ioctl(fd, VIDIOC_S_FMT, &fmt);

    v4l2_requestbuffers req{};
    req.count = BUFFER_COUNT;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    ioctl(fd, VIDIOC_REQBUFS, &req);

    std::vector<buffer> buffers(req.count);
    for (int i = 0; i < req.count; ++i) {
        v4l2_buffer buf{};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;
        ioctl(fd, VIDIOC_QUERYBUF, &buf);

        buffers[i].length = buf.length;
        buffers[i].start = mmap(NULL, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, buf.m.offset);
    }

    for (int i = 0; i < req.count; ++i) {
        v4l2_buffer buf{};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;
        ioctl(fd, VIDIOC_QBUF, &buf);
    }

    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    ioctl(fd, VIDIOC_STREAMON, &type);

    int sockfd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in serv_addr{};
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(TCP_PORT);
    serv_addr.sin_addr.s_addr = INADDR_ANY;
    int opt = 1;
    setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    bind(sockfd, (sockaddr*)&serv_addr, sizeof(serv_addr));
    listen(sockfd, 1);

    std::cout << "Waiting for client...\n";
    int clientfd = accept(sockfd, nullptr, nullptr);
    std::cout << "Client connected.\n";

    jpeg_compress_struct cinfo;
    jpeg_error_mgr jerr;
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);

    std::vector<unsigned char> rgb(WIDTH * HEIGHT * 3);
    JSAMPROW row_pointer[1];

    while (true) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(fd, &fds);
        select(fd + 1, &fds, NULL, NULL, NULL);

        v4l2_buffer buf{};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        ioctl(fd, VIDIOC_DQBUF, &buf);

        auto* yuyv = static_cast<unsigned char*>(buffers[buf.index].start);
        for (int i = 0, j = 0; i < WIDTH * HEIGHT * 2; i += 4, j += 6) {
            int y0 = yuyv[i] - 16;
            int u  = yuyv[i+1] - 128;
            int y1 = yuyv[i+2] - 16;
            int v  = yuyv[i+3] - 128;

            rgb[j+0] = clamp((298 * y0 + 409 * v + 128) >> 8);
            rgb[j+1] = clamp((298 * y0 - 100 * u - 208 * v + 128) >> 8);
            rgb[j+2] = clamp((298 * y0 + 516 * u + 128) >> 8);

            rgb[j+3] = clamp((298 * y1 + 409 * v + 128) >> 8);
            rgb[j+4] = clamp((298 * y1 - 100 * u - 208 * v + 128) >> 8);
            rgb[j+5] = clamp((298 * y1 + 516 * u + 128) >> 8);
        }

        unsigned char* jpeg_buf = nullptr;
        unsigned long jpeg_size = 0;

        jpeg_mem_dest(&cinfo, &jpeg_buf, &jpeg_size);
        cinfo.image_width = WIDTH;
        cinfo.image_height = HEIGHT;
        cinfo.input_components = 3;
        cinfo.in_color_space = JCS_RGB;
        jpeg_set_defaults(&cinfo);
        jpeg_set_quality(&cinfo, JPEG_QUALITY, TRUE);
        jpeg_start_compress(&cinfo, TRUE);

        while (cinfo.next_scanline < cinfo.image_height) {
            row_pointer[0] = &rgb[cinfo.next_scanline * WIDTH * 3];
            jpeg_write_scanlines(&cinfo, row_pointer, 1);
        }
        jpeg_finish_compress(&cinfo);

        uint32_t size_net = htonl(jpeg_size);
        send(clientfd, &size_net, sizeof(size_net), 0);
        send(clientfd, jpeg_buf, jpeg_size, 0);
        free(jpeg_buf);

        ioctl(fd, VIDIOC_QBUF, &buf);
    }

    jpeg_destroy_compress(&cinfo);
    for (const auto& b : buffers) munmap(b.start, b.length);
    close(clientfd);
    close(sockfd);
    close(fd);
    return 0;
}

