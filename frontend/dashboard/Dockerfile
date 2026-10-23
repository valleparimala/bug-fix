FROM nginx:1.27-alpine
COPY frontend/dashboard /usr/share/nginx/html

RUN printf 'server {\n  listen 80;\n  root /usr/share/nginx/html;\n  index index.html;\n  location /media/ {\n    alias /media/;\n    add_header Access-Control-Allow-Origin *;\n  }\n  location / {\n    try_files $uri $uri/ =404;\n  }\n  add_header Cache-Control "no-store";\n}\n' > /etc/nginx/conf.d/default.conf

CMD ["/bin/sh", "-c", "echo \"window.BACKEND_URL = '${Backend_Url}';\" > /usr/share/nginx/html/config.js && nginx -g 'daemon off;'"]
EXPOSE 80