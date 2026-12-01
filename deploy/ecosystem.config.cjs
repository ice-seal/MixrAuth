module.exports = {
  apps: [
    {
      name: 'mixrauth',
      cwd: './server',
      script: 'dist/index.js',
      instances: 1,
      exec_mode: 'fork',
      kill_timeout: 15000,
      env: {
        NODE_ENV: 'production',
        HOST: '127.0.0.1',
        PORT: '8080',
      },
    },
  ],
};
